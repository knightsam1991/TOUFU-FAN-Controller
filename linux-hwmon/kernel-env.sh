#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# 内核环境识别：版本判断、headers 定位、按发行版安装对应版本的 headers。
# 由 install.sh / update.sh 加载，不单独运行。

KVER="${KVER:-$(uname -r)}"

KMAJOR=0
KMINOR=0
KPATCH=0

kver_split() {
    local rest
    KMAJOR="${KVER%%.*}"
    rest="${KVER#*.}"
    if [ "$rest" = "$KVER" ]; then
        KMINOR=0
        KPATCH=0
        return 0
    fi
    KMINOR="${rest%%.*}"
    rest="${rest#*.}"
    if [ "$rest" = "$KMINOR" ]; then
        KPATCH=0
        return 0
    fi
    rest="${rest%%[!0-9]*}"
    KPATCH="${rest:-0}"
}

kver_split

# 当前内核是否 >= 指定主次版本
kver_ge() {
    local wmaj="$1" wmin="$2"
    if [ "$KMAJOR" -gt "$wmaj" ]; then return 0; fi
    if [ "$KMAJOR" -lt "$wmaj" ]; then return 1; fi
    if [ "$KMINOR" -ge "$wmin" ]; then return 0; fi
    return 1
}

require_kernel_version() {
    if kver_ge 5 15; then return 0; fi
    die "当前内核 ${KVER} 太旧，本驱动需要 5.15 或更高版本"
}

kernel_build_dir() {
    printf '/lib/modules/%s/build' "$KVER"
}

headers_release() {
    local d
    d="$(kernel_build_dir)"
    cat "$d/include/config/kernel.release" 2>/dev/null || true
}

# headers 存在且版本与运行内核一致
headers_ok() {
    local d rel
    d="$(kernel_build_dir)"
    [ -f "$d/Makefile" ] || return 1
    rel="$(headers_release)"
    if [ -n "$rel" ] && [ "$rel" != "$KVER" ]; then return 1; fi
    return 0
}

PKG_MGR=""
DISTRO_ID=""
DISTRO_LIKE=""

detect_pkg_mgr() {
    if command -v apt-get >/dev/null 2>&1; then PKG_MGR=apt
    elif command -v dnf >/dev/null 2>&1; then PKG_MGR=dnf
    elif command -v yum >/dev/null 2>&1; then PKG_MGR=yum
    elif command -v pacman >/dev/null 2>&1; then PKG_MGR=pacman
    elif command -v zypper >/dev/null 2>&1; then PKG_MGR=zypper
    else PKG_MGR=""
    fi
}

detect_distro() {
    DISTRO_ID=""
    DISTRO_LIKE=""
    if [ -r /etc/os-release ]; then
        DISTRO_ID="$( . /etc/os-release; printf '%s' "${ID:-}" )"
        DISTRO_LIKE="$( . /etc/os-release; printf '%s' "${ID_LIKE:-}" )"
    fi
    detect_pkg_mgr
}

check_environment() {
    if [ -f /.dockerenv ] || grep -qaE '(docker|lxc|containerd|kubepods)' /proc/1/cgroup 2>/dev/null; then
        warn "当前在容器内，容器无法加载内核模块，请在宿主机上运行本脚本"
    fi
    if grep -qi microsoft /proc/version 2>/dev/null; then
        warn "检测到 WSL，WSL 自带内核通常没有 headers，需要自行编译内核后才能编译模块"
    fi
}

APT_UPDATED=0

apt_update() {
    if [ "$PKG_MGR" != apt ]; then return 0; fi
    if [ "$APT_UPDATED" -eq 0 ]; then
        apt-get update -qq || true
        APT_UPDATED=1
    fi
}

run_pm() {
    case "$PKG_MGR" in
    apt)    DEBIAN_FRONTEND=noninteractive apt-get install -y -qq "$1" >/dev/null 2>&1 ;;
    dnf)    dnf install -y "$1" >/dev/null 2>&1 ;;
    yum)    yum install -y "$1" >/dev/null 2>&1 ;;
    pacman) pacman -S --needed --noconfirm "$1" >/dev/null 2>&1 ;;
    zypper) zypper --non-interactive install "$1" >/dev/null 2>&1 ;;
    *)      return 1 ;;
    esac
}

# 依次尝试候选包名，装上一个就返回
pkg_install() {
    local pkg
    if [ -z "$PKG_MGR" ]; then return 1; fi
    for pkg in "$@"; do
        if [ -n "$pkg" ] && run_pm "$pkg"; then return 0; fi
    done
    return 1
}

# Arch 系：先查运行内核属于哪个包，再回退到版本后缀猜测
arch_kernel_pkg() {
    local owner
    owner="$(pacman -Qoq "/usr/lib/modules/${KVER}/vmlinuz" 2>/dev/null | head -1 || true)"
    if [ -n "$owner" ]; then printf '%s' "$owner"; return 0; fi
    case "$KVER" in
    *-lts)      printf 'linux-lts' ;;
    *-zen)      printf 'linux-zen' ;;
    *-hardened) printf 'linux-hardened' ;;
    *-rt)       printf 'linux-rt' ;;
    *)          printf 'linux' ;;
    esac
}

# SUSE 系：内核包名带 flavor 后缀，如 -default / -rt
suse_flavor() {
    local f="${KVER##*-}"
    case "$f" in
    default|desktop|rt|rt-debug|preempt|azure|kvm|kvmsmall|debug|vanilla) printf '%s' "$f" ;;
    *) printf 'default' ;;
    esac
}

headers_hint() {
    case "$PKG_MGR" in
    apt)     printf 'sudo apt install linux-headers-%s' "$KVER" ;;
    dnf)     printf 'sudo dnf install kernel-devel-%s' "$KVER" ;;
    yum)     printf 'sudo yum install kernel-devel-%s' "$KVER" ;;
    pacman)  printf 'sudo pacman -S %s-headers' "$(arch_kernel_pkg)" ;;
    zypper)  printf 'sudo zypper install kernel-%s-devel' "$(suse_flavor)" ;;
    *)       printf '安装内核 headers 与 dkms' ;;
    esac
}

install_kernel_headers() {
    case "$PKG_MGR" in
    apt)
        apt_update
        pkg_install "linux-headers-${KVER}" linux-headers-generic
        ;;
    dnf|yum)
        pkg_install "kernel-devel-${KVER}" kernel-devel kernel-headers
        ;;
    pacman)
        pkg_install "$(arch_kernel_pkg)-headers"
        ;;
    zypper)
        pkg_install "kernel-$(suse_flavor)-devel" kernel-default-devel
        ;;
    *)
        return 1
        ;;
    esac
}

ensure_kernel_headers() {
    local rel
    if headers_ok; then return 0; fi

    log "安装 ${KVER} 的内核 headers"
    install_kernel_headers || true
    if headers_ok; then return 0; fi

    rel="$(headers_release)"
    if [ -n "$rel" ] && [ "$rel" != "$KVER" ]; then
        die "已安装的 headers 属于内核 ${rel}，与当前运行的 ${KVER} 不一致。重启进入新内核后重跑即可，或安装 ${KVER} 对应的 headers 包"
    fi
    die "找不到 ${KVER} 的内核 headers，请先执行：$(headers_hint)"
}

# 已安装但缺 headers 的其他内核，切过去启动时驱动不会自动编译
other_kernels_without_headers() {
    local d k out=""
    for d in /lib/modules/*; do
        [ -d "$d" ] || continue
        k="${d##*/}"
        if [ "$k" = "$KVER" ]; then continue; fi
        if [ ! -f "$d/build/Makefile" ]; then out="$out $k"; fi
    done
    printf '%s' "${out# }"
}

module_loaded() {
    lsmod 2>/dev/null | awk -v m="$MODULE" '$1 == m { found = 1 } END { exit !found }'
}

# 打印驱动状态。两台以上设备时按「名称 / 串口 / 完整序列号」列出对应关系，
# 上位机里认错设备（比如曲线打到另一台）时，看这张表就能判断是哪一端的问题。
show_status() {
    local f n sn port found=0
    printf '\n==> 当前状态\n'
    printf '行规程：\n'
    grep -i toufu /proc/tty/ldiscs 2>/dev/null || printf '  （未注册）\n'
    printf '模块：\n'
    if module_loaded; then
        lsmod 2>/dev/null | awk -v m="$MODULE" 'NR == 1 || $1 == m'
    else
        printf '  （未加载）\n'
    fi
    printf 'hwmon 设备：\n'
    for f in /sys/class/hwmon/hwmon*/name; do
        [ -r "$f" ] || continue
        n="$(cat "$f" 2>/dev/null || true)"
        case "$n" in
            TFC-*) ;;
            *) continue ;;
        esac
        sn="$(cat "${f%/name}/sn" 2>/dev/null || true)"
        port="$(cat "${f%/name}/port" 2>/dev/null || true)"
        [ -n "$sn" ] || sn="（旧版驱动无此项）"
        [ -n "$port" ] || port="（旧版驱动无此项）"
        printf '  %s\n' "${f%/name}"
        printf '    名称 %s   串口 %s\n' "$n" "$port"
        printf '    序列号 %s\n' "$sn"
        found=1
    done
    [ "$found" -eq 1 ] || printf '  （未发现，设备没插）\n'
}

# 把已经插着的设备接上驱动：重放 tty 的 add 事件，再对每路显式启动服务。
# 装完 / 更新完立即生效，不用拔插 USB，也不用重启。
attach_devices() {
    local sys t vid pid unit found=0
    if command -v udevadm >/dev/null 2>&1; then
        udevadm control --reload-rules || true
        udevadm trigger --action=add --subsystem-match=tty --sysname-match='ttyACM*' || true
        udevadm settle || true
    fi
    command -v systemctl >/dev/null 2>&1 || return 0
    for sys in /sys/class/tty/ttyACM*; do
        [ -e "$sys" ] || continue
        vid="$(cat "$sys/device/../idVendor" 2>/dev/null || true)"
        pid="$(cat "$sys/device/../idProduct" 2>/dev/null || true)"
        [ "$vid" = "1209" ] && [ "$pid" = "7e57" ] || continue
        t="${sys##*/}"
        unit="toufu-hwmon@${t}.service"
        found=1
        # 之前失败过的话先清掉 failed 计数，否则会被 start limit 拦住
        systemctl reset-failed "$unit" 2>/dev/null || true
        if systemctl start "$unit" 2>/dev/null; then
            printf '  /dev/%s 已接管（%s）\n' "$t" "$unit"
        else
            printf '  [提醒] %s 启动失败，拔插一次 USB 即可\n' "$unit"
        fi
    done
    if [ "$found" -eq 0 ]; then
        printf '  当前没有插入设备，插上后会自动接管\n'
        return 0
    fi
    sleep 1     # 给驱动一点时间完成首次探测，好让后面的状态检查看到 hwmon
}
