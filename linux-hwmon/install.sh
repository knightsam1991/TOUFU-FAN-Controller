#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# TouFu Fan Controller —— Linux hwmon 驱动安装
# 用法：sudo ./install.sh
# 首次安装或需要彻底重装时运行；只更新驱动请用 update.sh。
set -euo pipefail

NAME="toufu-hwmon"
MODULE="toufu_hwmon"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
KVER="$(uname -r)"
VERSION=""

log()  { printf '\n==> %s\n' "$*"; }
warn() { printf '\n[提醒] %s\n' "$*" >&2; }
die()  { printf '\n[错误] %s\n' "$*" >&2; exit 1; }

[ "$(id -u)" -eq 0 ] || die "请用 sudo 运行：sudo $0"
[ -f "$HERE/dkms.conf" ] || die "找不到 dkms.conf，请在 linux-hwmon 目录下运行"
[ -f "$HERE/kernel-env.sh" ] || die "缺少 kernel-env.sh，请使用完整的 linux-hwmon 目录"
# shellcheck source=kernel-env.sh
. "$HERE/kernel-env.sh"

VERSION="$(sed -n 's/^PACKAGE_VERSION="\([^"]*\)".*/\1/p' "$HERE/dkms.conf" | head -1)"
[ -n "$VERSION" ] || die "dkms.conf 里没有 PACKAGE_VERSION"
DST="/usr/src/${NAME}-${VERSION}"
[ "$HERE" != "$DST" ] || die "请在源码目录运行，不要用 /usr/src 下的副本"

have_ldattach() {
    command -v ldattach >/dev/null 2>&1 && return 0
    for p in /usr/sbin/ldattach /sbin/ldattach /usr/bin/ldattach; do
        [ -x "$p" ] && return 0
    done
    return 1
}

base_ready() {
    command -v gcc >/dev/null 2>&1 || return 1
    command -v make >/dev/null 2>&1 || return 1
    command -v dkms >/dev/null 2>&1 || return 1
    return 0
}

install_base_deps() {
    log "安装编译依赖"
    case "$PKG_MGR" in
    apt)
        apt_update
        pkg_install build-essential dkms \
            || die "依赖安装失败，请手动安装 build-essential 与 dkms 后重跑"
        ;;
    dnf|yum)
        pkg_install gcc make dkms \
            || die "依赖安装失败，请手动安装 gcc / make / dkms 后重跑"
        ;;
    pacman)
        pkg_install base-devel dkms \
            || die "依赖安装失败，请手动安装 base-devel 与 dkms 后重跑"
        ;;
    zypper)
        pkg_install gcc make dkms \
            || die "依赖安装失败，请手动安装 gcc / make / dkms 后重跑"
        ;;
    *)
        die "未识别的发行版，请手动安装 gcc / make / 内核 headers / dkms 后重跑"
        ;;
    esac
}

ensure_ldattach() {
    have_ldattach && return 0
    log "安装 util-linux"
    case "$PKG_MGR" in
    apt)
        apt_update
        pkg_install util-linux || warn "util-linux 安装失败"
        if apt-cache show util-linux-extra >/dev/null 2>&1; then
            pkg_install util-linux-extra || warn "util-linux-extra 安装失败"
        fi
        ;;
    dnf|yum|pacman|zypper)
        pkg_install util-linux || warn "util-linux 安装失败"
        ;;
    esac
    have_ldattach || die "缺少 ldattach，请安装 util-linux（Debian/Ubuntu 还需 util-linux-extra）后重跑"
}

stop_units() {
    command -v systemctl >/dev/null 2>&1 || return 0
    local units
    units="$(systemctl list-units --all --no-legend --plain 'toufu-hwmon@*' 2>/dev/null \
        | awk '{ print $1 }' || true)"
    [ -n "$units" ] || return 0
    log "停止正在运行的驱动服务"
    # shellcheck disable=SC2086
    systemctl stop $units 2>/dev/null || true
}

unload_module() {
    module_loaded || return 0
    log "卸载已加载的旧版本"
    modprobe -r "$MODULE" 2>/dev/null
}

remove_dkms_versions() {
    command -v dkms >/dev/null 2>&1 || return 0
    local versions v
    versions="$(dkms status -m "$NAME" 2>/dev/null \
        | awk -F'[/,:[:space:]]+' -v n="$NAME" '$1 == n { print $2 }' | sort -u || true)"
    [ -n "$versions" ] || return 0
    while IFS= read -r v; do
        [ -n "$v" ] || continue
        log "移除旧版本 ${v}"
        dkms remove -m "$NAME" -v "$v" --all || warn "旧版本 ${v} 移除失败，继续"
    done <<< "$versions"
}

log "TouFu 风扇控制器驱动安装（版本 ${VERSION}，内核 ${KVER}）"

detect_distro
check_environment
require_kernel_version

if ! base_ready; then
    install_base_deps
fi
ensure_kernel_headers
base_ready || die "依赖不完整，请确认 gcc / make / dkms 都已安装"
ensure_ldattach

if command -v mokutil >/dev/null 2>&1 && mokutil --sb-state 2>/dev/null | grep -qi 'enabled'; then
    warn "Secure Boot 已开启，未签名的模块会被系统拒绝加载。"
    warn "请先给模块做 MOK 签名（见 README），或在 BIOS 中关闭 Secure Boot。"
fi

stop_units
unload_module || die "旧版本仍在使用，请先退出正在运行的 CoolerControl 后重跑，或重启后重跑"
remove_dkms_versions

# DKMS 只需要这些文件。逐个复制而不是整目录拷贝：从只读的 U 盘运行时
# 也不会把盘上的 html / dll 之类带进 /usr/src。
SRC_FILES="toufu_hwmon.c Makefile dkms.conf kernel-env.sh install.sh update.sh uninstall.sh toufu-ldattach toufu-hwmon@.service 99-toufu-hwmon.rules toufu-hwmon.conf"

log "准备源码"
rm -rf "$DST"
mkdir -p "$DST"
for f in $SRC_FILES; do
    [ -f "$HERE/$f" ] || die "缺少文件 ${f}，请使用完整的驱动目录"
    cp "$HERE/$f" "$DST/$f"
done
chmod 755 "$DST"/*.sh "$DST/toufu-ldattach"

log "编译并安装"
dkms add -m "$NAME" -v "$VERSION" \
    || die "注册失败，可能残留了旧版本，请先运行 sudo ./uninstall.sh 再重试"
dkms clean -m "$NAME" -v "$VERSION" -k "$KVER" >/dev/null 2>&1 || true
if ! dkms build -m "$NAME" -v "$VERSION" -k "$KVER" --force; then
    die "编译失败，日志：/var/lib/dkms/${NAME}/${VERSION}/build/make.log"
fi
if ! dkms install -m "$NAME" -v "$VERSION" -k "$KVER" --force; then
    die "安装失败，日志：/var/lib/dkms/${NAME}/${VERSION}/build/make.log"
fi

log "安装系统配置"
install -m 644 "$DST/99-toufu-hwmon.rules" /etc/udev/rules.d/
install -D -m 644 "$DST/toufu-hwmon.conf" /etc/modules-load.d/toufu-hwmon.conf
install -m 644 "$DST/toufu-hwmon@.service" /etc/systemd/system/
install -m 755 "$DST/toufu-ldattach" /usr/local/bin/toufu-ldattach
if command -v systemctl >/dev/null 2>&1; then
    systemctl daemon-reload || true
fi

log "加载驱动"
if modprobe "$MODULE"; then
    log "接管已插入的设备"
    attach_devices
else
    warn "驱动加载失败。若开启了 Secure Boot，请先做 MOK 签名；详情见 journalctl -k | grep toufu"
fi

show_status

OTHERS="$(other_kernels_without_headers)"
if [ -n "$OTHERS" ]; then
    warn "以下内核缺少 headers，切到它们启动时驱动不会自动编译：${OTHERS}"
    warn "需要时为每个内核装好 headers，再执行 sudo dkms autoinstall"
fi

cat <<EOF

安装完成。常用检查：
  sensors                              温度和转速
  systemctl status 'toufu-hwmon@*'     驱动服务
  journalctl -k | grep toufu           内核日志

设备插着的话已经自动接管，不用拔插也不用重启；更新驱动用 sudo $HERE/update.sh，卸载用 sudo $HERE/uninstall.sh。
EOF
