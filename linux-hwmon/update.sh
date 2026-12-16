#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# TouFu Fan Controller —— Linux hwmon 驱动更新
# 用法：sudo ./update.sh
# 日常更新用本脚本，直接替换驱动，不需要先卸载。
set -euo pipefail

NAME="toufu-hwmon"
MODULE="toufu_hwmon"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
KVER="$(uname -r)"
VERSION=""
WAS_LOADED=0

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

command -v dkms >/dev/null 2>&1 || die "未安装 dkms，请先运行 sudo ./install.sh"
command -v gcc >/dev/null 2>&1 || die "未安装 gcc，请先运行 sudo ./install.sh"
command -v make >/dev/null 2>&1 || die "未安装 make，请先运行 sudo ./install.sh"

detect_distro
require_kernel_version
headers_ok || die "缺少 ${KVER} 的内核 headers，请先执行：$(headers_hint)"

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
    log "卸载旧版本"
    modprobe -r "$MODULE" 2>/dev/null
}

log "TouFu 风扇控制器驱动更新（版本 ${VERSION}，内核 ${KVER}）"

if module_loaded; then
    WAS_LOADED=1
fi

SRC_FILES="toufu_hwmon.c Makefile dkms.conf kernel-env.sh install.sh update.sh uninstall.sh toufu-ldattach toufu-hwmon@.service 99-toufu-hwmon.rules toufu-hwmon.conf"

log "同步源码"
mkdir -p "$DST"
for f in $SRC_FILES; do
    [ -f "$HERE/$f" ] || die "缺少文件 ${f}，请使用完整的驱动目录"
    cp "$HERE/$f" "$DST/$f"
done
chmod 755 "$DST"/*.sh "$DST/toufu-ldattach"

stop_units
unload_module || die "旧版本仍在使用，请先退出正在运行的 CoolerControl 后重跑，或重启后重跑"

if ! dkms status -m "$NAME" -v "$VERSION" 2>/dev/null | grep -q .; then
    log "登记到 DKMS"
    dkms add -m "$NAME" -v "$VERSION" \
        || die "登记失败，可能残留了旧版本，请先运行 sudo ./uninstall.sh 再重试"
fi

dkms clean -m "$NAME" -v "$VERSION" -k "$KVER" >/dev/null 2>&1 || true
if ! dkms build -m "$NAME" -v "$VERSION" -k "$KVER" --force; then
    if [ "$WAS_LOADED" -eq 1 ]; then
        warn "编译失败，已恢复更新前的驱动"
        modprobe "$MODULE" 2>/dev/null || true
    fi
    die "编译失败，日志：/var/lib/dkms/${NAME}/${VERSION}/build/make.log"
fi
if ! dkms install -m "$NAME" -v "$VERSION" -k "$KVER" --force; then
    if [ "$WAS_LOADED" -eq 1 ]; then
        warn "安装失败，已恢复更新前的驱动"
        modprobe "$MODULE" 2>/dev/null || true
    fi
    die "安装失败，日志：/var/lib/dkms/${NAME}/${VERSION}/build/make.log"
fi

log "更新系统配置"
install -m 644 "$DST/99-toufu-hwmon.rules" /etc/udev/rules.d/
install -D -m 644 "$DST/toufu-hwmon.conf" /etc/modules-load.d/toufu-hwmon.conf
install -m 644 "$DST/toufu-hwmon@.service" /etc/systemd/system/
install -m 755 "$DST/toufu-ldattach" /usr/local/bin/toufu-ldattach
if command -v systemctl >/dev/null 2>&1; then
    systemctl daemon-reload || true
fi

log "加载新版本"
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

更新完成。设备在线时会自动重新接上，hwmon 短暂消失再出现属正常现象。
EOF
