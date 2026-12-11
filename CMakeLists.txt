# fujibench - pin-level simulator of the Atari 800 and 800XL.
#
#   cmake -G Ninja -B build && ninja -C build             desktop build, writes ./fujibench
#   cmake -G Ninja -B build -DBACKEND=SOKOL_METAL          macOS
#   emcmake cmake -G Ninja -B build-web && ninja -C build-web   browser build in web/dist

cmake_minimum_required(VERSION 3.20)
project(fujibench C)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(CMAKE_C_FLAGS_RELEASE "-O3 -DNDEBUG")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CheckIPOSupported)
check_ipo_supported(RESULT HAVE_LTO OUTPUT LTO_ERR LANGUAGES C)

set(SIM_SRC
  src/net_sim.c src/ic_models.c src/ic_models_xl.c src/ic_models_a2.c src/machine.c src/apple2.c src/flux.c src/disk2.c src/paste.c src/analog.c src/atari800.c
  src/atari800_board_data.c src/atari800xl_board_data.c
    src/atari130xe_board_data.c src/d810_board_data.c src/blocks/fujinet/board_data.c
  src/bench.c src/sio_cable.c
  src/antic.c src/gtia.c src/pokey.c src/pia6520.c
  src/cartridge.c src/sio_disk.c src/drive810.c src/drive810_board.c src/fd1771.c src/riot6532.c
  src/png_out.c src/chips_impl.c
  src/blocks/fujinet/esp32.c src/blocks/fujinet/fujinet.c src/tnfs.c src/fn_netio.c src/logic.c
  roms/altirraos_800.c roms/altirraos_xl.c roms/altirra_basic.c roms/fuji_basic.c roms/drive810_fw.c roms/fujinet_autorun.c roms/apple2_roms.c)
set(APP_SRC
  src/main.c src/ui.c src/ui_logic.c src/inspector.c src/hexedit.c src/diskview.c
  src/file_browser.c src/chipstate.c src/tv.c src/vidout.c src/pcb_art.c src/pcb_gpu.c src/core/graph.c src/blocks/cart/cart.c firmware/cart/mapper.c src/bench_cart.c src/bench_fujinet.c src/blocks/monitor/monitor.c src/bench_monitor.c
  src/blocks/joystick/joystick.c src/bench_joystick.c)

add_executable(fujibench ${SIM_SRC} ${APP_SRC} src/sokol_impl.c)
target_include_directories(fujibench PRIVATE src chips roms third_party firmware/cart)
target_compile_options(fujibench PRIVATE -g -Wall -Wextra -Wno-unused-parameter)
if(HAVE_LTO)
  set_property(TARGET fujibench PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
endif()

set(SOKOL_WARN -Wno-unused-but-set-variable -Wno-sign-compare -Wno-unused-variable)

if(EMSCRIPTEN)
  set(WEB_DIR ${CMAKE_SOURCE_DIR}/web/dist)
  target_compile_definitions(fujibench PRIVATE SOKOL_GLES3)
  target_compile_options(fujibench PRIVATE -msimd128 -pthread ${SOKOL_WARN})
  target_link_options(fujibench PRIVATE
    -msimd128 -pthread
    -sUSE_WEBGL2=1 -sFULL_ES3=1 -sPTHREAD_POOL_SIZE=6
    -sINITIAL_MEMORY=134217728 -sSTACK_SIZE=2097152
    "-sEXPORTED_FUNCTIONS=[\"_main\",\"_malloc\",\"_free\",\"_wasm_load_uploaded_file\",\"_wasm_boot_fujinet\",\"_wasm_test_report\",\"_wasm_bench_add_display\",\"_wasm_paste_text\",\"_wasm_paste_left\",\"_wasm_screen_text\",\"_wasm_bench_display_cable\",\"_wasm_bench_remove_display\"]"
    "-sEXPORTED_RUNTIME_METHODS=[\"HEAPU8\",\"stringToUTF8\",\"lengthBytesUTF8\",\"UTF8ToString\"]"
    "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/carts@/carts"
    "SHELL:--preload-file ${CMAKE_SOURCE_DIR}/web/assets@/assets"
    "SHELL:--shell-file ${CMAKE_SOURCE_DIR}/web/shell.html")
  set_target_properties(fujibench PROPERTIES
    OUTPUT_NAME index SUFFIX ".html" RUNTIME_OUTPUT_DIRECTORY ${WEB_DIR}
    LINK_DEPENDS ${CMAKE_SOURCE_DIR}/web/shell.html)
  add_custom_command(TARGET fujibench POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/web/coi-serviceworker.js ${CMAKE_SOURCE_DIR}/web/_headers ${WEB_DIR})
else()
  set(BACKEND SOKOL_VULKAN CACHE STRING "sokol graphics backend: SOKOL_VULKAN, SOKOL_GLCORE, SOKOL_METAL, SOKOL_D3D11")
  target_compile_definitions(fujibench PRIVATE ${BACKEND})
  set_target_properties(fujibench PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR})

  if(WIN32)
    set_source_files_properties(src/sokol_impl.c PROPERTIES COMPILE_OPTIONS
      "${SOKOL_WARN};-Wno-cast-function-type;-Wno-unknown-pragmas")
    target_link_options(fujibench PRIVATE -static)
    target_link_libraries(fujibench PRIVATE kernel32 user32 gdi32 shell32 opengl32 ws2_32 m)
  elseif(APPLE)
    set_source_files_properties(src/sokol_impl.c PROPERTIES COMPILE_OPTIONS
      "-x;objective-c;-Wno-deprecated-declarations;${SOKOL_WARN}")
    target_link_libraries(fujibench PRIVATE "-framework Cocoa" "-framework QuartzCore"
                                            "-framework OpenGL" "-framework AudioToolbox")
  else()
    set_source_files_properties(src/sokol_impl.c PROPERTIES COMPILE_OPTIONS "${SOKOL_WARN}")
    if(BACKEND STREQUAL "SOKOL_VULKAN")
      target_link_libraries(fujibench PRIVATE X11 Xi Xcursor vulkan asound dl pthread m)
    else()
      target_link_libraries(fujibench PRIVATE X11 Xi Xcursor GL asound dl pthread m)
    endif()
  endif()

  # VBXE: the Verilog core in vbxe/, run through Verilator. Left out when Verilator is missing
  # or with -DVBXE=OFF.
  option(VBXE "Build the VBXE core (needs Verilator)" ON)
  set(VBXE_CORE_DIR "${CMAKE_SOURCE_DIR}/vbxe" CACHE PATH "VBXE core source")
  if(VBXE)
    find_program(VERILATOR_BIN verilator)
    if(VERILATOR_BIN)
      enable_language(CXX)
      find_package(verilator QUIET HINTS $ENV{VERILATOR_ROOT})
    endif()
  endif()
  if(VBXE AND verilator_FOUND)
    add_library(vbxecore STATIC ${VBXE_CORE_DIR}/capi/vbxe_fpga.cpp)
    target_include_directories(vbxecore PUBLIC ${VBXE_CORE_DIR}/capi)
    target_compile_options(vbxecore PRIVATE -O3)
    verilate(vbxecore PREFIX Vvbxe_top TOP_MODULE vbxe_top
      SOURCES ${VBXE_CORE_DIR}/capi/vbxe_fpga.vlt ${VBXE_CORE_DIR}/rtl/vbxe_top.v
      INCLUDE_DIRS ${VBXE_CORE_DIR}/rtl
      VERILATOR_ARGS -O3 --x-assign fast --x-initial fast --noassert --pins-inout-enables -Wno-fatal
                     -Wno-PROCASSINIT -Wno-UNUSEDSIGNAL +define+VBXE_EXTERNAL_PALETTE
                     -y ${VBXE_CORE_DIR}/rtl)
    target_compile_definitions(fujibench PRIVATE HAVE_VBXE VBXE_PAL_DIR="${VBXE_CORE_DIR}/rtl")
    target_sources(fujibench PRIVATE src/vbxe_board_data.c)
    target_link_libraries(fujibench PRIVATE vbxecore)
    set_target_properties(fujibench PROPERTIES LINKER_LANGUAGE CXX)
  elseif(VBXE)
    message(STATUS "Verilator not found: building without the VBXE core")
  endif()

  # libcurl gives the FujiNet's N: devices HTTP and HTTPS; without it those opens fail.
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(CURL QUIET IMPORTED_TARGET libcurl)
    if(CURL_FOUND)
      target_compile_definitions(fujibench PRIVATE HAVE_CURL)
      target_link_libraries(fujibench PRIVATE PkgConfig::CURL)
    endif()
  endif()
endif()
