# SPDX-License-Identifier: MIT
# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
# Target board: 自研 TOUFU-FAN 网络版主板（RP2354A / QFN-60，30 GPIO + 片内 2 MB Flash）
#   板级头文件在 ./boards/toufu_rp2354a.h，关键是 PICO_RP2350A 1 与 2 MB Flash。
# ====================================================================================
set(PICO_BOARD toufu_rp2354a CACHE STRING "Board type" FORCE)
set(PICO_BOARD_HEADER_DIRS "${CMAKE_CURRENT_LIST_DIR}/boards" CACHE STRING "PICO board header directories")

cmake_minimum_required(VERSION 3.13)

include(${CMAKE_CURRENT_LIST_DIR}/pico_sdk_import.cmake)

project(TouFuFanController C CXX ASM)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

pico_sdk_init()

# ---- Windows KB5124008 兼容性修复（TinyUSB issue #3914）----
# SDK 2.3.1 自带 TinyUSB 的 ncm_device.c 把 wNdbInDivisor/wNdbOutDivisor 硬编码为 1，
# Windows 2026-09 更新后拒收该值 → 网卡代码 10。项目内 vendor 了修复版 (divisor=4)，
# 这里把 SDK 目标里的原版源文件剔除，避免重复定义。
get_target_property(_tusb_dev_srcs tinyusb_device_base INTERFACE_SOURCES)
if (_tusb_dev_srcs)
    foreach (_s IN LISTS _tusb_dev_srcs)
        if (_s MATCHES "class/net/ncm_device\\.c$")
            list(REMOVE_ITEM _tusb_dev_srcs ${_s})
        endif()
    endforeach()
    set_property(TARGET tinyusb_device_base PROPERTY INTERFACE_SOURCES "${_tusb_dev_srcs}")
endif()

# lwIP 头文件搜索路径（lwipopts.h 在 src/，arch/cc.h 由 pico_lwip_arch 提供）
set(LWIP_INCLUDE_DIRS
    ${PICO_SDK_PATH}/lib/lwip/src/include
)

add_executable(TouFuFanController
    src/main.c
    src/rom_id.c           # 设备唯一 ID：OTP 优先，缺失时 Flash 固化随机 ID
    src/usb_descriptors.c
    src/msc_disk.c         # MSC 只读盘：控制页地址卡片（按 UID/IP 动态生成）
    src/msc_auto.c         # U 盘按电脑自动显隐：新电脑出盘、看过网页后不再出
    src/host_comm.c
    src/fan_io.c
    src/onewire.c
    src/ds18b20.c
    # onewire.pio 由 pioasm 在构建时生成 onewire.pio.h（1-Wire 时序引擎）
    # ---- USB 网卡地基 ----
    src/usbnet.c
    src/net/dhserver.c
    src/net/dnserver.c
    src/net/mdns.c         # 极简 mDNS 应答：TFC-XXXX.local 在 Linux/macOS 也能解析
    src/net/ncm_device.c   # vendor 修复版：divisor=4，兼容 Windows KB5124008
    # NCM 模式：rndis_reports.c 不需要（NCM 协议由 ncm_device.c 处理）
    # ---- Web 管理界面 + 曲线控制 ----
    src/fan_profile.c
    src/cfg_store.c        # 配置落盘：Flash 末尾环形日志（1 KB/条 + CRC16）
    src/preset_store.c     # 10 组配置预设：日志区前 10 扇区，每组独占 1 扇区
    src/history.c          # 每通道 30 分钟转速历史：RAM 环形缓冲 36 KB
    src/webui.c
)

target_include_directories(TouFuFanController PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/src
    ${CMAKE_CURRENT_LIST_DIR}/src/net   # ndis.h 等（TinyUSB 类驱动可能引用）
    ${CMAKE_CURRENT_BINARY_DIR}         # msc_files.h（构建时生成）
    ${PICO_SDK_PATH}/lib/tinyusb/src
    ${PICO_SDK_PATH}/lib/tinyusb/src/class/net   # vendor ncm_device.c 需要的 ncm.h/net_device.h
    ${LWIP_INCLUDE_DIRS}
)

# ---- 虚拟盘内容：Windows 插件 + Linux 驱动 + 根目录模板，构建时打包进 Flash ----
# usb-dist/ 是唯一输入：插件和驱动由 tools/sync-usb-dist.py 从各自工程同步过来，
# 根目录的控制页/说明模板放在 usb-dist/root/*.in，运行时只替换 IP 与主机名。
# 所以只拿到 firmware-net/ 一个文件夹也能编译出带安装包的完整固件。
# CONFIGURE_DEPENDS 让构建系统在 usb-dist/ 增删文件后自动重跑 configure。
# 需要 Python 3 生成 msc_files.h：脚本只用标准库，不需要 pip 安装任何包。
find_package(Python3 COMPONENTS Interpreter QUIET)

# 可选：找不到 Python 3 时，配置阶段尝试通过系统包管理器自动安装（默认关闭）
# 构建输出一律使用 ASCII 英文，避免在非 UTF-8 代码页的终端（如英文 / 日文 Windows）里乱码
option(TOUFU_AUTO_INSTALL_PYTHON
       "Try to install Python 3 automatically if missing (winget on Windows, Homebrew on macOS)" OFF)

if(NOT Python3_Interpreter_FOUND AND TOUFU_AUTO_INSTALL_PYTHON)
    set(_toufu_py_installed FALSE)
    if(WIN32)
        find_program(_toufu_winget winget)
        if(_toufu_winget)
            message(STATUS "Python 3 not found, trying to install Python 3.12 via winget ...")
            execute_process(
                COMMAND ${_toufu_winget} install -e --id Python.Python.3.12
                        --scope user --accept-source-agreements --accept-package-agreements
                RESULT_VARIABLE _toufu_install_result
                TIMEOUT 600)
            if(_toufu_install_result STREQUAL "0")
                set(_toufu_py_installed TRUE)
            else()
                message(WARNING "winget failed to install Python (result: ${_toufu_install_result})")
            endif()
        else()
            message(WARNING "winget not found; cannot install Python automatically. Please install it manually as shown below.")
        endif()
    elseif(APPLE)
        find_program(_toufu_brew brew)
        if(_toufu_brew)
            message(STATUS "Python 3 not found, trying to install Python 3 via Homebrew ...")
            execute_process(
                COMMAND ${_toufu_brew} install python3
                RESULT_VARIABLE _toufu_install_result
                TIMEOUT 600)
            if(_toufu_install_result STREQUAL "0")
                set(_toufu_py_installed TRUE)
            else()
                message(WARNING "Homebrew failed to install Python (result: ${_toufu_install_result})")
            endif()
        else()
            message(WARNING "Homebrew not found; cannot install Python automatically. Please install it manually as shown below.")
        endif()
    else()
        message(WARNING "Automatic Python installation is not supported on this platform. Please install it manually as shown below.")
    endif()

    if(_toufu_py_installed)
        # 刚安装的 Python 还没进入当前进程的 PATH，直接到默认安装目录找一次
        if(WIN32)
            file(GLOB _toufu_py_candidates
                 "$ENV{LOCALAPPDATA}/Programs/Python/Python3*/python.exe"
                 "$ENV{ProgramFiles}/Python3*/python.exe")
            list(SORT _toufu_py_candidates)
            list(REVERSE _toufu_py_candidates)
            if(_toufu_py_candidates)
                list(GET _toufu_py_candidates 0 _toufu_py_exe)
                set(Python3_EXECUTABLE "${_toufu_py_exe}" CACHE FILEPATH "Python 3 interpreter" FORCE)
            endif()
        endif()
        find_package(Python3 COMPONENTS Interpreter)
    endif()
endif()

if(NOT Python3_Interpreter_FOUND)
    message(FATAL_ERROR
        "Building the firmware requires Python 3 (only to pack usb-dist/ into msc_files.h; "
        "standard library only, no pip packages needed).\n"
        "Please install Python 3 and re-run CMake configure:\n"
        "  Windows       : winget install -e --id Python.Python.3.12\n"
        "                  (or https://www.python.org/downloads/ - check 'Add python.exe to PATH')\n"
        "  Debian/Ubuntu : sudo apt install python3\n"
        "  Fedora/RHEL   : sudo dnf install python3\n"
        "  Arch          : sudo pacman -S python\n"
        "  macOS         : brew install python3\n"
        "Alternatively, configure with -DTOUFU_AUTO_INSTALL_PYTHON=ON to let CMake try to install it "
        "(Windows / macOS).")
endif()

file(GLOB_RECURSE MSC_PACK_SRC CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/usb-dist/*)
list(APPEND MSC_PACK_SRC ${CMAKE_CURRENT_LIST_DIR}/tools/gen_msc_files.py)

add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/msc_files.h
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/tools/gen_msc_files.py
            --out ${CMAKE_CURRENT_BINARY_DIR}/msc_files.h
    DEPENDS ${MSC_PACK_SRC}
    COMMENT "Packing virtual USB drive content (plugin + Linux driver + root templates)"
    VERBATIM)

add_custom_target(msc_pack DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/msc_files.h)
add_dependencies(TouFuFanController msc_pack)

# ---- 栈：SDK 默认只有 2 KB（StackSize = 0x800），本工程不够用 ----
# 最深的调用链是：main → usbnet_poll → ethernet_input → ip4_input → tcp_input
#   → http_recv → handle_request → build_status_json，中间还有 tcp_output
#   → linkoutput。lwIP 本身就有好几层，再叠加本工程的局部缓冲。
# 栈溢出不会报错，只会静默踩坏相邻的 .bss（lwIP 的 pcb/pbuf 池就在旁边），
# 表现是"偶尔卡死、状态错乱、设备消失又回来"—— 典型的偶发故障。
#
# 上限就是 4 KB：栈段固定放在 SCRATCH_Y，那块 SRAM 一共只有 4 KB，
# 设 0x2000 会直接链接失败（region SCRATCH_Y overflowed）。
# 另外把所有 KB 级的缓冲（cfg_store 的记录缓冲、JSON 拼接的 item）
# 都从栈上挪走了，4 KB 是原来的两倍且实际占用很低。
target_compile_definitions(TouFuFanController PRIVATE PICO_STACK_SIZE=0x1000)

target_link_libraries(TouFuFanController
    pico_stdlib
    hardware_pio          # 1-Wire PIO 时序引擎（onewire.pio）
    pico_unique_id         # rom_id：OTP 芯片 ID
    pico_rand              # rom_id：TRNG 生成固化 ID
    hardware_pwm
    hardware_flash
    tinyusb_device
    # lwIP：只链接需要的部分（NO_SYS 裸机，自己实现 sys_now/sys_arch_*）
    pico_lwip_core
    pico_lwip_core4
    pico_lwip_netif
    pico_lwip_arch
)

pico_add_extra_outputs(TouFuFanController)

# 1-Wire 位引擎：onewire.pio -> ${CMAKE_CURRENT_BINARY_DIR}/onewire.pio.h
pico_generate_pio_header(TouFuFanController ${CMAKE_CURRENT_LIST_DIR}/src/onewire.pio)

pico_enable_stdio_usb(TouFuFanController 0)
# 本固件不做 printf 输出，stdio UART 关掉：既不占引脚，也避免阻塞式输出拖慢主循环。
# 状态观察走 USB CDC 协议与网页 /api/status。
pico_enable_stdio_uart(TouFuFanController 0)
