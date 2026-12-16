#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# TouFu Fan Controller —— Linux hwmon 驱动卸载
# 用法：sudo ./uninstall.sh
# 卸载后风扇交还固件本地曲线。
set -euo pipefail

NAME="toufu-hwmon"
MODULE="toufu_hwmon"

log()  { printf '\n==> %s\n' "$*"; }
warn() { printf '\n[提醒] %s\n' "$*" >&2; }
die()  { printf '\n[错误] %s\n' "$*" >&2; exit 1; }

[ "$(id -u)" -eq 0 ] || die "请用 sudo 运行：sudo $0"

module_loaded() {
    lsmod 2>/dev/null | awk -v m="$MODULE" '$1 == m { found = 1 } END { exit !found }'
}

log "停止驱动服务"
if command -v systemctl >/dev/null 2>&1; then
    units="$(systemctl list-units --all --no-legend --plain 'toufu-hwmon@*' 2>/dev/null \
        | awk '{ print $1 }' || true)"
    if [ -n "$units" ]; then
        # shellcheck disable=SC2086
        systemctl stop $units 2>/dev/null || true
        # shellcheck disable=SC2086
        systemctl disable $units 2>/dev/null || true
    fi
fi

log "卸载驱动"
if module_loaded; then
    if ! modprobe -r "$MODULE" 2>/dev/null; then
        warn "驱动仍在使用，暂时无法卸载；文件已删除，重启后彻底失效。"
        warn "想立即卸载请先退出正在运行的 CoolerControl。"
    fi
else
    printf '  驱动未加载，跳过。\n'
fi

log "清理 DKMS"
if command -v dkms >/dev/null 2>&1; then
    versions="$(dkms status -m "$NAME" 2>/dev/null \
        | awk -F'[/,:[:space:]]+' -v n="$NAME" '$1 == n { print $2 }' | sort -u || true)"
    if [ -n "$versions" ]; then
        while IFS= read -r v; do
            [ -n "$v" ] || continue
            printf '  移除 %s/%s\n' "$NAME" "$v"
            dkms remove -m "$NAME" -v "$v" --all || warn "版本 ${v} 移除失败，继续"
        done <<< "$versions"
    else
        printf '  没有登记项，跳过。\n'
    fi
else
    warn "找不到 dkms，按文件清理。"
fi

log "删除安装的文件"
rm -f /etc/udev/rules.d/99-toufu-hwmon.rules
rm -f /etc/modules-load.d/toufu-hwmon.conf
rm -f /etc/systemd/system/toufu-hwmon@.service
rm -f /usr/local/bin/toufu-ldattach

for f in /lib/modules/*/extra/toufu_hwmon.ko; do
    if [ -f "$f" ]; then
        rm -f "$f"
    fi
done

for d in /usr/src/"${NAME}"-*; do
    if [ -d "$d" ]; then
        rm -rf "$d"
    fi
done
rm -rf "/var/lib/dkms/${NAME}"

log "刷新系统配置"
if command -v udevadm >/dev/null 2>&1; then
    udevadm control --reload-rules || true
    udevadm trigger 2>/dev/null || true
fi
if command -v systemctl >/dev/null 2>&1; then
    systemctl daemon-reload || true
fi
if command -v depmod >/dev/null 2>&1; then
    depmod -a 2>/dev/null || true
fi

cat <<EOF

卸载完成。风扇已交还固件本地曲线。
如果用的是 fancontrol，它的 /etc/fancontrol 配置需要自行删除。
上面提示驱动仍在使用时，重启一次即可彻底移除。
EOF
