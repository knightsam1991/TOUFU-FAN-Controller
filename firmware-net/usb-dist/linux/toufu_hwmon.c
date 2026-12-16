// SPDX-License-Identifier: GPL-2.0-only
/*
 * toufu_hwmon - TOUFU 风扇控制器：USB 串口转 hwmon
 *
 * 在 CDC 串口上挂一条行规程，把设备的温度、转速、占空比映射成标准 hwmon
 * 属性，sensors / fancontrol / CoolerControl 可直接使用。
 * 串口协议定义见固件 firmware-net/src/host_comm.c。
 */
#include <linux/module.h>
#include <linux/version.h>
#include <linux/kernel.h>
#include <linux/device.h>
#include <linux/list.h>
#include <linux/tty.h>
#include <linux/tty_ldisc.h>
#include <linux/platform_device.h>
#include <linux/hwmon.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/completion.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/minmax.h>
#include <linux/bitops.h>

#define DRV_NAME        "toufu_hwmon"
#define LDISC_NAME      "toufu"
#define TOUFU_MAX_FAN   16
#define TOUFU_MAX_TEMP  16
#define TOUFU_RX_BUF    256
#define TOUFU_CMD_MS    500     /* 单条命令超时 */
#define TOUFU_TICK_MS   1000    /* 更新周期：每秒一轮 */
#define TOUFU_BOOT_MS   300     /* 挂上后等设备就绪 */

/* 串口命令码 */
enum {
    CMD_RPM_ALL = 0x00,
    CMD_PWM_SET = 0x02,
    CMD_HW_INFO = 0x05,
    CMD_GET_SN  = 0x08,
    CMD_TEMP_ALL = 0x09,
    CMD_HOST_MASK = 0x0B,
    CMD_STATE_GET = 0x0C,
};

/* 温度通道标签：ch0 板载、ch1 外接，多余的通道用 "Temp #n"。
 * 导出为 tempN_label，sensors / CoolerControl 里显示 BRT、RMT。 */
static const char *const toufu_temp_label[] = { "BRT", "RMT" };

/* 持久设备：hwmon 挂在这里，跨串口拔插存在。
 * 拔线只断开 tty，不注销 hwmon、不释放本结构，读继续返回最后的缓存值。 */
struct toufu_dev {
    struct list_head node;
    struct device *hwmon_dev;
    char sn[17];                        /* 完整 16 位 SN，设备匹配用 */
    char name[32];                      /* hwmon 显示名：TFC- + SN 后四位 */

    int fan_count;
    int ctrl_count;
    int temp_count;
    u16 rpm[TOUFU_MAX_FAN];
    long temp[TOUFU_MAX_TEMP];          /* 毫摄氏度 */
    bool temp_valid[TOUFU_MAX_TEMP];
    char temp_label[TOUFU_MAX_TEMP][12]; /* tempN_label 文本 */
    u8 pwm_pct[TOUFU_MAX_FAN];
    unsigned long claimed;              /* bit i = 通道 i 由上位机接管 */
    spinlock_t state_lock;              /* 保护 pwm_pct / claimed / state_seq */
    u32 state_seq;                      /* 每次写 pwm/enable 递增，回读时检测并发修改 */

    /* hwmon config 数组必须以 0 结尾 */
    u32 fan_cfg[TOUFU_MAX_FAN + 1];
    u32 pwm_cfg[TOUFU_MAX_FAN + 1];
    u32 temp_cfg[TOUFU_MAX_TEMP + 1];
    struct hwmon_channel_info ch_fan;
    struct hwmon_channel_info ch_pwm;
    struct hwmon_channel_info ch_temp;
    const struct hwmon_channel_info *info[4];
    struct hwmon_chip_info chip_info;

    struct toufu *sess;                 /* 当前会话，NULL = 离线 */
    char port[16];                      /* 当前挂着的串口名，离线为空 */

    /* 本设备专属的父设备，名字里带 SN。
     * 多台同时插时，hwmon 节点的 sysfs 路径因此各自独立，
     * 不会都挂在同一个 platform 设备下面。 */
    struct platform_device *pdev;
};

/* 会话：每次 ldisc open 创建，拔线即销毁，串口收发与调度都在这里 */
struct toufu {
    struct tty_struct *tty;
    struct toufu_dev *dev;

    char sn[17];                        /* 识别阶段读到的完整 SN */
    char name[32];                      /* 识别阶段的显示名：TFC-XXXX */
    int fan_count;
    int ctrl_count;
    int temp_count;

    struct mutex io_lock;               /* 一次只有一条在途命令 */
    spinlock_t rx_lock;
    u8 rx[TOUFU_RX_BUF + 1];            /* 多留 1 字节做 '\0' */
    unsigned int rx_len;
    bool rx_complete;
    struct completion resp;

    struct delayed_work dwork;
    bool stopping;
    unsigned int retry;
    unsigned long pwm_dirty;            /* bit i = 通道 i 待下发 */
};

static LIST_HEAD(toufu_devs);
static DEFINE_MUTEX(toufu_devs_lock);

/* 每个设备一个父设备（platform 总线），名字 = toufu_<SN 后四位>。
 * 这样 /sys/devices/platform/toufu_TFC-9C5A/ 下只有一台设备的 hwmon，
 * 上位机按路径区分设备时不会互相串。 */
#define TOUFU_PDEV_NAME_MAX 32

/* ---------------- 十六进制小工具 ---------------- */
static int hexval(u8 c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

static int hex2(const u8 *p)
{
    int a = hexval(p[0]), b = hexval(p[1]);
    return (a < 0 || b < 0) ? -1 : ((a << 4) | b);
}

static int hex4(const u8 *p)
{
    int v = 0, i;
    for (i = 0; i < 4; i++) {
        int n = hexval(p[i]);
        if (n < 0) return -1;
        v = (v << 4) | n;
    }
    return v;
}

/* 应答快照：rx/rx_len 由 receive_buf（kworker 上下文）在 rx_lock 下写，
 * 读取侧统一先拷贝一份，避免无锁访问的数据竞争（KCSAN 会报）。 */
static unsigned int toufu_rx_snapshot(struct toufu *s, char *out, size_t cap)
{
    unsigned long flags;
    unsigned int n;

    spin_lock_irqsave(&s->rx_lock, flags);
    n = s->rx_len;
    if (n >= cap) n = (unsigned int)(cap - 1);
    memcpy(out, s->rx, n);
    out[n] = '\0';
    spin_unlock_irqrestore(&s->rx_lock, flags);
    return n;
}

/* 从应答里取 "KEY:" 后面两个 hex 字符；没有返回 -1 */
static int hwinfo_field(const u8 *buf, const char *key)
{
    const char *p = strstr((const char *)buf, key);
    if (!p) return -1;
    return hex2((const u8 *)p + strlen(key));
}

/* ---------------- 应答解析（对快照做解析，不直接读共享的 s->rx） ---------------- */
static void parse_rpm(const char *rx, struct toufu_dev *d)
{
    const u8 *p;

    if (!d) return;
    p = (const u8 *)rx + 4;               /* "<00|" */
    while (*p) {
        int idx, val;
        while (*p == ';' || *p == ' ') p++;
        if (!*p || p[2] != ':') break;
        idx = hex2(p);
        val = hex4(p + 3);
        if (idx >= 0 && val >= 0 && idx < d->fan_count)
            d->rpm[idx] = (u16)val;
        p += 7;                          /* "ii:HHHH" */
    }
}

static void parse_temp(const char *rx, struct toufu_dev *d)
{
    const u8 *p;

    if (!d) return;
    p = (const u8 *)rx + 4;               /* "<09|" */
    while (*p) {
        int idx, raw;
        while (*p == ';' || *p == ' ') p++;
        if (!*p || p[2] != ':' || p[4] != ':') break;
        idx = hex2(p);
        raw = hex4(p + 5);
        if (idx >= 0 && idx < d->temp_count) {
            if (p[3] == '1' && raw >= 0 && raw != 0x8000) {
                /* 1/16 ℃ → 毫摄氏度：raw * 1000 / 16 = raw * 125 / 2 */
                d->temp[idx] = (long)(s16)raw * 125 / 2;
                d->temp_valid[idx] = true;
            } else {
                d->temp_valid[idx] = false;
            }
        }
        p += 9;                          /* "ii:o:HHHH" */
    }
}

/* 0x0C 回读结果：<0C|MMMM;ii:pp;...
 * MMMM = 生效接管位图（高字节在前），ii:pp = 通道号与当前实际输出百分比。 */
struct toufu_state {
    u16 mask;
    bool mask_valid;
    u8 duty[TOUFU_MAX_FAN];
    bool duty_valid[TOUFU_MAX_FAN];
};

static void parse_state(const char *rx, struct toufu_state *st)
{
    const u8 *p = (const u8 *)rx + 4;    /* "<0C|" */
    int mask = hex4(p);

    if (mask < 0)
        return;
    st->mask = (u16)mask;
    st->mask_valid = true;
    p += 4;

    while (*p) {
        int idx, val;

        while (*p == ';' || *p == ' ') p++;
        if (!p[0]) break;
        if (!p[1] || p[2] != ':' || !p[3] || !p[4]) break;
        idx = hex2(p);
        val = hex2(p + 3);
        if (idx >= 0 && val >= 0 && idx < TOUFU_MAX_FAN && val <= 100) {
            st->duty[idx] = (u8)val;
            st->duty_valid[idx] = true;
        }
        p += 5;                          /* "ii:pp" */
        if (*p && *p != ';' && *p != ' ')
            break;
    }
}

static int parse_sn(const char *rx, struct toufu *s)
{
    const u8 *p = (const u8 *)rx + 4;    /* "<08|" */
    static const char hexchars[] = "0123456789ABCDEF";
    int n = 0, i, off;

    while (*p && *p != '|' && *p != '\r' && *p != '\n' && n < 16) {
        int v = hexval(*p);
        if (v < 0) return -EPROTO;
        s->sn[n++] = hexchars[v];         /* 统一大写，避免大小写变化被当成另一台 */
        p++;
    }
    if (n == 0) return -EPROTO;          /* SN 必须是非空 hex */
    s->sn[n] = '\0';

    /* 显示名：TFC- + SN 后四位，不足四位就全用 */
    off = n > 4 ? n - 4 : 0;
    memcpy(s->name, "TFC-", 4);
    for (i = off; i < n; i++)
        s->name[4 + i - off] = hexchars[hexval((u8)s->sn[i])];
    s->name[4 + n - off] = '\0';
    return 0;
}

static int toufu_cmd(struct toufu *s, const char *cmd, u8 expect);
static int toufu_attach(struct toufu *s);

/* 识别设备：读 SN(08) 和硬件信息(05)，通道数全部来自设备上报。
 * SN 为空或硬件信息非法就拒绝挂接，避免误挂到别的 CDC 设备。 */
static int toufu_identify(struct toufu *s)
{
    char line[TOUFU_RX_BUF + 1];
    int fans, ctrl, temps;
    int attempt, ok;

    ok = 0;
    for (attempt = 0; attempt < 2 && !ok; attempt++) {
        if (toufu_cmd(s, ">08\r\n", CMD_GET_SN))
            continue;
        toufu_rx_snapshot(s, line, sizeof(line));
        if (!parse_sn(line, s))
            ok = 1;
    }
    if (!ok)
        return -ENODEV;

    ok = 0;
    for (attempt = 0; attempt < 2 && !ok; attempt++) {
        if (toufu_cmd(s, ">05\r\n", CMD_HW_INFO))
            continue;
        toufu_rx_snapshot(s, line, sizeof(line));
        fans  = hwinfo_field((const u8 *)line, "FAN_CHANNELS_TOTAL:");
        ctrl  = hwinfo_field((const u8 *)line, "CONTROL_CHANNELS:");
        temps = hwinfo_field((const u8 *)line, "TEMP_CHANNELS:");
        if (fans >= 1 && fans <= TOUFU_MAX_FAN &&
            temps >= 0 && temps <= TOUFU_MAX_TEMP) {
            s->fan_count  = fans;
            /* 没有 CONTROL_CHANNELS 时按一路风扇一路控制处理 */
            s->ctrl_count = (ctrl >= 1 && ctrl <= fans) ? ctrl : fans;
            s->temp_count = temps;
            ok = 1;
        }
    }
    if (!ok)
        return -ENODEV;

    return 0;
}

/* ---------------- 串口收发 ---------------- */
static int toufu_write_raw(struct toufu *s, const char *cmd)
{
    int len = strlen(cmd), ret;
    if (!s->tty || !s->tty->ops || !s->tty->ops->write)
        return -ENODEV;
    ret = s->tty->ops->write(s->tty, (const u8 *)cmd, len);
    if (ret < 0) return ret;
    return (ret == len) ? 0 : -EIO;
}

/* 发一条命令并等应答；返回 0 表示已收到可用的 <XX|... 帧（用 toufu_rx_snapshot 取快照解析） */
static int toufu_cmd(struct toufu *s, const char *cmd, u8 expect)
{
    unsigned long flags;
    unsigned long left;
    char line[TOUFU_RX_BUF + 1];
    unsigned int len;
    int ret;

    mutex_lock(&s->io_lock);

    spin_lock_irqsave(&s->rx_lock, flags);
    s->rx_len = 0;
    s->rx[0] = '\0';
    s->rx_complete = false;
    reinit_completion(&s->resp);
    spin_unlock_irqrestore(&s->rx_lock, flags);

    ret = toufu_write_raw(s, cmd);
    if (ret) goto out;

    left = wait_for_completion_timeout(&s->resp, msecs_to_jiffies(TOUFU_CMD_MS));
    if (!left) {
        pr_warn_ratelimited(DRV_NAME ": command %02x timed out\n", expect);
        ret = -ETIMEDOUT;
        goto out;
    }

    len = toufu_rx_snapshot(s, line, sizeof(line));
    if (len < 4 || line[0] != '<' || hex2((const u8 *)line + 1) != expect) {
        ret = -EPROTO;
        goto out;
    }

    switch (expect) {
    case CMD_RPM_ALL:  parse_rpm(line, s->dev);   break;
    case CMD_TEMP_ALL: parse_temp(line, s->dev);  break;
    default: break;                     /* 其余应答由调用方用快照解析 */
    }
    ret = 0;

out:
    mutex_unlock(&s->io_lock);
    return ret;
}

/* ---------------- hwmon 回调（drvdata = struct toufu_dev） ---------------- */
static umode_t toufu_is_visible(const void *data, enum hwmon_sensor_types type,
                                u32 attr, int channel)
{
    switch (type) {
    case hwmon_temp:
        return (attr == hwmon_temp_input || attr == hwmon_temp_label) ? 0444 : 0;
    case hwmon_fan:
        return (attr == hwmon_fan_input) ? 0444 : 0;
    case hwmon_pwm:
        return (attr == hwmon_pwm_input || attr == hwmon_pwm_enable) ? 0644 : 0;
    default:
        return 0;
    }
}

static int toufu_read(struct device *dev, enum hwmon_sensor_types type,
                      u32 attr, int channel, long *val)
{
    struct toufu_dev *d = dev_get_drvdata(dev);
    unsigned long flags;

    switch (type) {
    case hwmon_temp:
        if (attr != hwmon_temp_input || channel >= d->temp_count)
            return -EOPNOTSUPP;
        /* 探头掉线时报 0，而不是 -ENODATA。
         * 读失败会让 CoolerControl 这类上位机把它当成警报（默认按 100 ℃
         * 处理），报 0 才是“没有读数”的样子。哪个通道有效见 temp_valid。 */
        *val = d->temp_valid[channel] ? d->temp[channel] : 0;
        return 0;
    case hwmon_fan:
        if (attr != hwmon_fan_input || channel >= d->fan_count)
            return -EOPNOTSUPP;
        /* 离线时返回最后的缓存值 */
        *val = d->rpm[channel];
        return 0;
    case hwmon_pwm:
        if (channel < 0 || channel >= d->ctrl_count)
            return -EOPNOTSUPP;
        if (attr == hwmon_pwm_enable) {
            /* 1 = 上位机接管；2 = 交还固件本地曲线 */
            spin_lock_irqsave(&d->state_lock, flags);
            *val = test_bit(channel, &d->claimed) ? 1 : 2;
            spin_unlock_irqrestore(&d->state_lock, flags);
            return 0;
        }
        if (attr != hwmon_pwm_input)
            return -EOPNOTSUPP;
        /* 缓存的是百分比（由写入和 0x0C 回读维护），hwmon 用 0..255 */
        spin_lock_irqsave(&d->state_lock, flags);
        *val = DIV_ROUND_CLOSEST((long)d->pwm_pct[channel] * 255, 100);
        spin_unlock_irqrestore(&d->state_lock, flags);
        return 0;
    default:
        return -EOPNOTSUPP;
    }
}

/* 只有温度通道有 label；返回的指针指向持久设备里的静态缓冲，读写都安全 */
static int toufu_read_string(struct device *dev, enum hwmon_sensor_types type,
                             u32 attr, int channel, const char **str)
{
    struct toufu_dev *d = dev_get_drvdata(dev);

    if (type != hwmon_temp || attr != hwmon_temp_label ||
        channel < 0 || channel >= d->temp_count)
        return -EOPNOTSUPP;

    *str = d->temp_label[channel];
    return 0;
}

static int toufu_write(struct device *dev, enum hwmon_sensor_types type,
                       u32 attr, int channel, long val)
{
    struct toufu_dev *d = dev_get_drvdata(dev);
    struct toufu *s;
    unsigned int pct;
    unsigned long flags;

    if (type != hwmon_pwm || channel < 0 || channel >= d->ctrl_count)
        return -EOPNOTSUPP;

    /* pwmN_enable：1 = 上位机接管，0 或 >= 2 = 交还固件自动曲线。
     * 取消接管时清掉 claimed 位，下一轮 0x0B 掩码不带这一位，固件就会
     * 清 host_on 并退回本地曲线。 */
    if (attr == hwmon_pwm_enable) {
        if (val < 0 || val > 5)
            return -EINVAL;
        spin_lock_irqsave(&d->state_lock, flags);
        if (val == 1)
            set_bit(channel, &d->claimed);
        else
            clear_bit(channel, &d->claimed);
        d->state_seq++;
        spin_unlock_irqrestore(&d->state_lock, flags);
        return 0;
    }

    if (attr != hwmon_pwm_input)
        return -EOPNOTSUPP;

    /* 先夹到 hwmon 合法范围，避免 val 极大时 val*100 溢出 */
    val = clamp_val(val, 0, 255);
    pct = clamp_val(DIV_ROUND_CLOSEST(val * 100, 255), 0, 100);
    spin_lock_irqsave(&d->state_lock, flags);
    d->pwm_pct[channel] = (u8)pct;
    set_bit(channel, &d->claimed);
    d->state_seq++;
    spin_unlock_irqrestore(&d->state_lock, flags);

    /* 只标待下发，不立即唤醒：高频写不会增加串口流量 */
    mutex_lock(&toufu_devs_lock);
    s = d->sess;
    if (s) {
        unsigned long flags;
        spin_lock_irqsave(&s->rx_lock, flags);
        set_bit(channel, &s->pwm_dirty);
        spin_unlock_irqrestore(&s->rx_lock, flags);
    }
    mutex_unlock(&toufu_devs_lock);
    return 0;
}

static const struct hwmon_ops toufu_hwmon_ops = {
    .is_visible    = toufu_is_visible,
    .read          = toufu_read,
    .read_string   = toufu_read_string,
    .write         = toufu_write,
};

/* ---------------- 身份属性 ----------------
 * sn  : 完整 16 位序列号，和固件 0x08 上报的一致
 * port: 当前挂着的串口（ttyACMx），离线时为 "-"
 * 两台设备同时插时，用这两个文件就能确认哪个 hwmon 对应哪台机器。 */
static ssize_t sn_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct toufu_dev *d = dev_get_drvdata(dev);
    return sysfs_emit(buf, "%s\n", d->sn);
}
static DEVICE_ATTR_RO(sn);

static ssize_t port_show(struct device *dev, struct device_attribute *attr, char *buf)
{
    struct toufu_dev *d = dev_get_drvdata(dev);
    const char *p;

    mutex_lock(&toufu_devs_lock);
    p = d->port[0] ? d->port : "-";
    mutex_unlock(&toufu_devs_lock);

    return sysfs_emit(buf, "%s\n", p);
}
static DEVICE_ATTR_RO(port);

/* temp_valid：每个温度通道是否读到有效值，例如 "1 0" 表示 BRT 正常、RMT 掉了。
 * 掉线通道的 tempN_input 报 0，靠这个文件才能区分“真的是 0 ℃”和“没有探头”。 */
static ssize_t temp_valid_show(struct device *dev, struct device_attribute *attr,
                               char *buf)
{
    struct toufu_dev *d = dev_get_drvdata(dev);
    int i, len = 0;

    for (i = 0; i < d->temp_count && len < PAGE_SIZE - 2; i++)
        len += sysfs_emit_at(buf, len, "%s%d", i ? " " : "",
                             d->temp_valid[i] ? 1 : 0);
    if (len == 0)
        return sysfs_emit(buf, "\n");

    return len + sysfs_emit_at(buf, len, "\n");
}
static DEVICE_ATTR_RO(temp_valid);

static struct attribute *toufu_hwmon_attrs[] = {
    &dev_attr_sn.attr,
    &dev_attr_port.attr,
    &dev_attr_temp_valid.attr,
    NULL
};

static const struct attribute_group toufu_hwmon_group = {
    .attrs = toufu_hwmon_attrs,
};

static const struct attribute_group *toufu_hwmon_groups[] = {
    &toufu_hwmon_group,
    NULL
};

/* 注册 hwmon 设备。父设备是本设备专属的 platform device，
 * 拔线时 tty 销毁不影响 hwmon 节点。 */
static int toufu_dev_register(struct toufu_dev *d, struct toufu *s)
{
    char pname[TOUFU_PDEV_NAME_MAX];
    int i, ret;

    spin_lock_init(&d->state_lock);
    strscpy(d->sn, s->sn, sizeof(d->sn));
    strscpy(d->name, s->name, sizeof(d->name));
    d->fan_count  = s->fan_count;
    d->ctrl_count = s->ctrl_count;
    d->temp_count = s->temp_count;

    for (i = 0; i < d->fan_count; i++)  d->fan_cfg[i]  = HWMON_F_INPUT;
    for (i = 0; i < d->ctrl_count; i++) d->pwm_cfg[i]  = HWMON_PWM_INPUT | HWMON_PWM_ENABLE;
    for (i = 0; i < d->temp_count; i++) {
        d->temp_cfg[i] = HWMON_T_INPUT | HWMON_T_LABEL;
        if (i < ARRAY_SIZE(toufu_temp_label))
            strscpy(d->temp_label[i], toufu_temp_label[i],
                    sizeof(d->temp_label[i]));
        else
            snprintf(d->temp_label[i], sizeof(d->temp_label[i]),
                     "Temp #%d", i + 1);
    }

    d->ch_fan.type  = hwmon_fan;   d->ch_fan.config  = d->fan_cfg;
    d->ch_pwm.type  = hwmon_pwm;   d->ch_pwm.config  = d->pwm_cfg;
    d->ch_temp.type = hwmon_temp; d->ch_temp.config = d->temp_cfg;
    d->info[0] = &d->ch_temp;
    d->info[1] = &d->ch_fan;
    d->info[2] = &d->ch_pwm;
    d->chip_info.ops  = &toufu_hwmon_ops;
    d->chip_info.info = d->info;

    /* 父设备名带 SN：同一台设备换串口也还是同一条 sysfs 路径 */
    snprintf(pname, sizeof(pname), DRV_NAME "_%s", d->name);
    d->pdev = platform_device_register_simple(pname, -1, NULL, 0);
    if (IS_ERR(d->pdev)) {
        ret = PTR_ERR(d->pdev);
        d->pdev = NULL;
        dev_err(s->tty->dev, "toufu: parent device register failed: %d\n", ret);
        return ret;
    }

    d->hwmon_dev = hwmon_device_register_with_info(&d->pdev->dev, d->name, d,
                                                   &d->chip_info, toufu_hwmon_groups);
    if (IS_ERR(d->hwmon_dev)) {
        ret = PTR_ERR(d->hwmon_dev);
        d->hwmon_dev = NULL;
        dev_err(s->tty->dev, "toufu: hwmon register failed: %d\n", ret);
        platform_device_unregister(d->pdev);
        d->pdev = NULL;
        return ret;
    }

    /* 日志里带上 hwmon 序号和串口，两台设备时一眼能看出谁是谁 */
    dev_info(d->hwmon_dev,
             "toufu: %s on %s, %d fans / %d controls / %d temps, sn %s\n",
             dev_name(d->hwmon_dev), s->tty->name,
             d->fan_count, d->ctrl_count, d->temp_count, d->sn);
    return 0;
}

/* 把会话绑定到持久设备。同一 SN 已有一路在线时拒绝第二路，
 * 避免两台 SN 相同的设备操作同一个 hwmon。 */
static int toufu_claim(struct toufu_dev *d, struct toufu *s)
{
    int ret = 0;

    mutex_lock(&toufu_devs_lock);
    if (d->sess && d->sess != s) {
        ret = -EBUSY;
    } else {
        d->sess = s;
        strscpy(d->port, s->tty->name, sizeof(d->port));
    }
    mutex_unlock(&toufu_devs_lock);

    if (!ret)
        s->dev = d;
    return ret;
}

/* 识别设备并按 SN 复用已有的 hwmon，没有就新建。
 * 复用时保留缓存值与接管位图。 */
static int toufu_attach(struct toufu *s)
{
    struct toufu_dev *d, *found = NULL;
    bool created = false, discard = false;
    int ret;

    ret = toufu_identify(s);
    if (ret)
        return ret;

    /* 先在锁外查一次：命中就直接复用，不必持锁做重操作 */
    mutex_lock(&toufu_devs_lock);
    list_for_each_entry(d, &toufu_devs, node) {
        if (!strcmp(d->sn, s->sn)) {
            found = d;
            break;
        }
    }
    mutex_unlock(&toufu_devs_lock);

    if (!found) {
        /* 设备注册（含 sysfs 创建）在锁外完成，避免持全局锁做重操作 */
        d = kzalloc(sizeof(*d), GFP_KERNEL);
        if (!d)
            return -ENOMEM;
        ret = toufu_dev_register(d, s);
        if (ret) {
            kfree(d);
            return ret;
        }
        /* 上锁复查：并发的另一路可能已按同一 SN 建好，避免重复 hwmon */
        mutex_lock(&toufu_devs_lock);
        list_for_each_entry(found, &toufu_devs, node) {
            if (!strcmp(found->sn, s->sn))
                break;
        }
        if (&found->node == &toufu_devs) {   /* 没找到，用刚建的 */
            list_add(&d->node, &toufu_devs);
            found = d;
            created = true;
        } else {
            /* 已被另一路抢先建好，稍后在锁外释放刚建的 */
            discard = true;
        }
        mutex_unlock(&toufu_devs_lock);

        if (discard) {
            hwmon_device_unregister(d->hwmon_dev);
            platform_device_unregister(d->pdev);
            kfree(d);
        }
    }

    ret = toufu_claim(found, s);
    if (ret)
        return ret;

    if (found->fan_count != s->fan_count ||
        found->ctrl_count != s->ctrl_count ||
        found->temp_count != s->temp_count)
        dev_warn(found->hwmon_dev,
                 "toufu: channel layout changed (%d/%d/%d -> %d/%d/%d); "
                 "reload the module to rebuild hwmon\n",
                 found->fan_count, found->ctrl_count, found->temp_count,
                 s->fan_count, s->ctrl_count, s->temp_count);

    if (!created)
        dev_info(found->hwmon_dev, "toufu: reattached on %s\n", s->tty->name);
    return 0;
}

/* ---------------- 调度 ----------------
 * 每秒一轮：占空比 → 接管掩码 → 转速 → 温度，发完即空闲到下一轮。
 * 空闲很重要：固件是单核，串口一直忙会拖慢它的网页服务。 */
static void toufu_work(struct work_struct *work)
{
    struct toufu *s = container_of(work, struct toufu, dwork.work);
    struct toufu_dev *d;
    struct toufu_state st;
    unsigned long pending;
    unsigned long flags;
    unsigned int want_mask;
    u32 seq0;
    char cmd[32];
    char line[TOUFU_RX_BUF + 1];
    bool ok = true;
    int i, ch;

    if (s->stopping || !s->tty)
        return;

    if (!s->dev) {
        int ret = toufu_attach(s);
        if (ret) {
            if (++s->retry % 10 == 1)
                dev_warn(s->tty->dev,
                         "toufu: identify failed on %s (%d), retry %u\n",
                         s->tty->name, ret, s->retry);
            schedule_delayed_work(&s->dwork, msecs_to_jiffies(TOUFU_TICK_MS));
            return;
        }
        /* 复用设备时把接管过的通道标为待下发，恢复占空比与掩码 */
        spin_lock_irqsave(&s->dev->state_lock, flags);
        want_mask = (unsigned int)s->dev->claimed;
        spin_unlock_irqrestore(&s->dev->state_lock, flags);
        spin_lock_irqsave(&s->rx_lock, flags);
        s->pwm_dirty |= want_mask;
        spin_unlock_irqrestore(&s->rx_lock, flags);
    }
    d = s->dev;

    /* 记下本轮开始时的缓存版本与接管意图：若发送/回读期间用户又写了
     * pwmN 或 pwmN_enable，本轮回读结果作废，避免覆盖新写入的值。 */
    spin_lock_irqsave(&d->state_lock, flags);
    seq0 = d->state_seq;
    want_mask = 0;
    for (i = 0; i < d->ctrl_count && i < 16; i++)
        if (test_bit(i, &d->claimed))
            want_mask |= 1u << i;
    spin_unlock_irqrestore(&d->state_lock, flags);

    /* 1) 下发本轮待写的占空比 */
    spin_lock_irqsave(&s->rx_lock, flags);
    pending = s->pwm_dirty;
    s->pwm_dirty = 0;
    spin_unlock_irqrestore(&s->rx_lock, flags);

    for_each_set_bit(ch, &pending, TOUFU_MAX_FAN) {
        u8 pct;

        if (ch >= d->ctrl_count) continue;
        spin_lock_irqsave(&d->state_lock, flags);
        pct = d->pwm_pct[ch];
        spin_unlock_irqrestore(&d->state_lock, flags);
        snprintf(cmd, sizeof(cmd), ">02%02X%02X\r\n", ch, pct);
        if (toufu_cmd(s, cmd, CMD_PWM_SET)) {
            ok = false;
            /* 发送失败：把待发位补回去，下一轮重试，别静默丢掉这次写入 */
            spin_lock_irqsave(&s->rx_lock, flags);
            set_bit(ch, &s->pwm_dirty);
            spin_unlock_irqrestore(&s->rx_lock, flags);
        }
    }

    /* 2) 接管掩码：只声明被上位机接管的通道，其余交还固件本地曲线 */
    snprintf(cmd, sizeof(cmd), ">0B%02X%02X\r\n",
             want_mask & 0xFFu, (want_mask >> 8) & 0xFFu);
    if (toufu_cmd(s, cmd, CMD_HOST_MASK))
        ok = false;

    /* 3) 回读实际输出占空比与生效接管位图，回填 hwmon 缓存。
     * 旧固件不支持 0x0C 时回 ERR，parse_state 判无效后直接跳过。 */
    if (ok && toufu_cmd(s, ">0C\r\n", CMD_STATE_GET) == 0) {
        memset(&st, 0, sizeof(st));
        toufu_rx_snapshot(s, line, sizeof(line));
        parse_state(line, &st);
        spin_lock_irqsave(&d->state_lock, flags);
        if (d->state_seq == seq0) {
            if (st.mask_valid) {
                unsigned long m = st.mask;

                if (d->ctrl_count < 16)
                    m &= (1UL << d->ctrl_count) - 1;
                d->claimed = m;
            }
            for (i = 0; i < d->ctrl_count; i++)
                if (st.duty_valid[i])
                    d->pwm_pct[i] = st.duty[i];
        }
        spin_unlock_irqrestore(&d->state_lock, flags);
    }

    /* 4) 转速 */
    toufu_cmd(s, ">00\r\n", CMD_RPM_ALL);

    /* 5) 温度 */
    if (d->temp_count > 0)
        toufu_cmd(s, ">09\r\n", CMD_TEMP_ALL);

    schedule_delayed_work(&s->dwork, msecs_to_jiffies(TOUFU_TICK_MS));
}

/* ---------------- 行规程回调 ---------------- */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 0)
static void toufu_receive_buf(struct tty_struct *tty, const u8 *cp,
                              const u8 *fp, size_t count)
#else
static void toufu_receive_buf(struct tty_struct *tty, const unsigned char *cp,
                              const char *fp, int count)
#endif
{
    struct toufu *s = tty->disc_data;
    unsigned long flags;
    size_t i;

    if (!s || s->stopping) return;

    spin_lock_irqsave(&s->rx_lock, flags);
    for (i = 0; i < count; i++) {
        u8 c = cp[i];
        if (s->rx_complete)
            break;                      /* 等 worker 取走这一帧再收下一帧 */
        if (c == '\n') {
            if (s->rx_len > 0) {
                s->rx[s->rx_len] = '\0';
                s->rx_complete = true;
                complete(&s->resp);
            }
            break;
        }
        if (s->rx_len < TOUFU_RX_BUF) {
            s->rx[s->rx_len++] = c;
            s->rx[s->rx_len] = '\0';
        } else {
            s->rx_len = 0;              /* 超长帧丢弃，等下一个换行 */
        }
    }
    spin_unlock_irqrestore(&s->rx_lock, flags);
}

static void toufu_flush_buffer(struct tty_struct *tty)
{
    struct toufu *s = tty->disc_data;
    unsigned long flags;
    if (!s) return;
    spin_lock_irqsave(&s->rx_lock, flags);
    s->rx_len = 0;
    s->rx[0] = '\0';
    s->rx_complete = false;
    spin_unlock_irqrestore(&s->rx_lock, flags);
}

static void toufu_hangup(struct tty_struct *tty)
{
    struct toufu *s = tty->disc_data;

    if (!s) return;
    s->stopping = true;
    complete(&s->resp);                  /* 唤醒正在等应答的 worker */
}

static int toufu_ldisc_open(struct tty_struct *tty)
{
    struct toufu *s;

    s = kzalloc(sizeof(*s), GFP_KERNEL);
    if (!s) return -ENOMEM;

    mutex_init(&s->io_lock);
    spin_lock_init(&s->rx_lock);
    init_completion(&s->resp);
    INIT_DELAYED_WORK(&s->dwork, toufu_work);

    s->tty = tty;
    tty_kref_get(tty);
    tty->disc_data = s;
    tty->receive_room = TOUFU_RX_BUF;

    schedule_delayed_work(&s->dwork, msecs_to_jiffies(TOUFU_BOOT_MS));
    return 0;
}

static void toufu_ldisc_close(struct tty_struct *tty)
{
    struct toufu *s = tty->disc_data;

    if (!s) return;
    s->stopping = true;
    cancel_delayed_work_sync(&s->dwork);

    /* 尽力交还控制权；设备已拔掉时写失败无妨 */
    toufu_write_raw(s, ">0B0000\r\n");

    /* 只断开与持久设备的关联：hwmon 不注销、缓存保留，下次插回按 SN 复用。
     * 接管位要清掉，否则下次插回会带着旧占空比重新接管。 */
    if (s->dev) {
        int i;
        unsigned long flags;
        mutex_lock(&toufu_devs_lock);
        if (s->dev->sess == s) {
            s->dev->sess = NULL;
            spin_lock_irqsave(&s->dev->state_lock, flags);
            s->dev->claimed = 0;
            s->dev->state_seq++;
            spin_unlock_irqrestore(&s->dev->state_lock, flags);
            s->dev->port[0] = '\0';
            /* 设备不在了，温度不再可信：留着上次的值会当成真实读数 */
            for (i = 0; i < s->dev->temp_count; i++)
                s->dev->temp_valid[i] = false;
        }
        mutex_unlock(&toufu_devs_lock);
    }

    tty->disc_data = NULL;
    tty_kref_put(s->tty);
    kfree(s);                           /* 只销毁会话，持久设备保留 */
}

static struct tty_ldisc_ops toufu_ldisc_ops = {
    .name         = LDISC_NAME,
    .owner        = THIS_MODULE,
    .open         = toufu_ldisc_open,
    .close        = toufu_ldisc_close,
    .flush_buffer = toufu_flush_buffer,
    .hangup       = toufu_hangup,
    .receive_buf  = toufu_receive_buf,
};

/* ---------------- 模块装载 ---------------- */
static int ldisc_num;
module_param(ldisc_num, int, 0444);
MODULE_PARM_DESC(ldisc_num, "line discipline number, 0 = auto (try 29..25)");

static int __init toufu_init(void)
{
    static const int candidates[] = { 29, 28, 27, 26, 25 };
    int ret = -EBUSY, chosen = -1, i;

    if (ldisc_num > 0) {
        toufu_ldisc_ops.num = ldisc_num;
        ret = tty_register_ldisc(&toufu_ldisc_ops);
        if (!ret) chosen = ldisc_num;
    } else {
        for (i = 0; i < ARRAY_SIZE(candidates); i++) {
            toufu_ldisc_ops.num = candidates[i];
            ret = tty_register_ldisc(&toufu_ldisc_ops);
            if (!ret) { chosen = candidates[i]; break; }
        }
    }
    if (ret) {
        pr_err(DRV_NAME ": no free tty line discipline number\n");
        return ret;
    }
    pr_info(DRV_NAME ": ready (ldisc %d)\n", chosen);
    return 0;
}

static void __exit toufu_exit(void)
{
    struct toufu_dev *d, *tmp;

    tty_unregister_ldisc(&toufu_ldisc_ops);

    /* 注销所有持久设备：先 hwmon，再父设备 */
    mutex_lock(&toufu_devs_lock);
    list_for_each_entry_safe(d, tmp, &toufu_devs, node) {
        if (d->hwmon_dev)
            hwmon_device_unregister(d->hwmon_dev);
        if (d->pdev)
            platform_device_unregister(d->pdev);
        list_del(&d->node);
        kfree(d);
    }
    mutex_unlock(&toufu_devs_lock);
}

module_init(toufu_init);
module_exit(toufu_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("TOUFU FAN");
MODULE_DESCRIPTION("TouFu Fan Controller CDC serial to hwmon bridge");
MODULE_ALIAS("tty-ldisc-25");
MODULE_ALIAS("tty-ldisc-26");
MODULE_ALIAS("tty-ldisc-27");
MODULE_ALIAS("tty-ldisc-28");
MODULE_ALIAS("tty-ldisc-29");
