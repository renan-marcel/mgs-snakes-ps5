# PS5 build: the initial cache (cmake -C ps5/ps5-cache.cmake), next to cmake/ps5-toolchain.cmake.
# Sources fetched beforehand (ps5/tools/fetch-deps.py) when build/ps5/deps/deps.cmake exists.
include("${CMAKE_CURRENT_LIST_DIR}/../build/ps5/deps/deps.cmake" OPTIONAL)

set(CMAKE_BUILD_TYPE Release CACHE STRING "")

# Aurora: Dawn and SDL3 built from source with the rest; none of the parts the game does not use
set(AURORA_DAWN_PROVIDER vendor CACHE STRING "" FORCE)
set(AURORA_SDL3_PROVIDER vendor CACHE STRING "" FORCE)
set(AURORA_SDL3_LINKAGE static CACHE STRING "" FORCE)
set(AURORA_DAWN_LINKAGE static CACHE STRING "" FORCE)

# Dawn: Vulkan only (as ps5/dawn/build-dawn.sh)
foreach(option DAWN_ENABLE_NULL DAWN_ENABLE_D3D11 DAWN_ENABLE_D3D12 DAWN_ENABLE_METAL DAWN_ENABLE_DESKTOP_GL
        DAWN_ENABLE_OPENGLES DAWN_ENABLE_WEBGPU_ON_WEBGPU DAWN_ENABLE_SWIFTSHADER DAWN_USE_X11 DAWN_USE_WAYLAND
        DAWN_USE_GLFW DAWN_USE_WINDOWS_UI DAWN_BUILD_SAMPLES DAWN_BUILD_TESTS DAWN_BUILD_BENCHMARKS
        DAWN_BUILD_PROTOBUF DAWN_ENABLE_SPIRV_VALIDATION DAWN_ENABLE_INSTALL
        TINT_BUILD_CMD_TOOLS TINT_BUILD_TESTS TINT_BUILD_BENCHMARKS TINT_BUILD_GLSL_WRITER
        TINT_BUILD_GLSL_VALIDATOR TINT_BUILD_HLSL_WRITER TINT_BUILD_MSL_WRITER TINT_BUILD_NULL_WRITER
        TINT_BUILD_IR_BINARY)
    set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
set(DAWN_ENABLE_VULKAN ON CACHE BOOL "" FORCE)
set(TINT_BUILD_SPV_WRITER ON CACHE BOOL "" FORCE)

# SDL3: static, the dummy video and audio drivers only (the console's display, pad and sound come in from
# outside: Dawn's PS5 surface source, a virtual joystick, sceAudioOut), no OS services the console lacks
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_DUMMYVIDEO ON CACHE BOOL "" FORCE)
set(SDL_DUMMYAUDIO ON CACHE BOOL "" FORCE)
set(SDL_DISKAUDIO OFF CACHE BOOL "" FORCE)
foreach(option SDL_X11 SDL_WAYLAND SDL_KMSDRM SDL_OFFSCREEN SDL_VULKAN SDL_OPENGL SDL_OPENGLES SDL_GPU SDL_RENDER
        SDL_HIDAPI_LIBUSB SDL_HIDAPI_JOYSTICK SDL_CAMERA SDL_DIALOG SDL_TRAY SDL_PROCESS
        SDL_DBUS SDL_IBUS SDL_LIBUDEV SDL_ALSA SDL_JACK SDL_PIPEWIRE SDL_PULSEAUDIO SDL_SNDIO SDL_OSS
        SDL_LIBURING SDL_RPATH SDL_INSTALL)
    set(${option} OFF CACHE BOOL "" FORCE)
endforeach()
# The DualSense comes in as a virtual joystick (ps5/game/ps5_pad.cpp); SDL builds that driver only with HIDAPI on
# (dep_option), so HIDAPI is on without any of its device backends
set(SDL_HIDAPI ON CACHE BOOL "" FORCE)
set(SDL_VIRTUAL_JOYSTICK ON CACHE BOOL "" FORCE)
# (Aurora initialises haptic with the gamepad, SDL_INIT_HAPTIC: SDL's dummy haptic driver on the console)
set(SDL_HAPTIC ON CACHE BOOL "" FORCE)
# (a "Unix" without X11 or Wayland on purpose: SDL otherwise stops the configure)
set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)

# Tracy (always added by Aurora, TRACY_ENABLE off) asks every FreeBSD for libexecinfo; the console has none
# (backtrace comes from the platform layer): any name stops the search ("-lc", which the title link ignores)
set(EXECINFO_LIBRARY c CACHE STRING "" FORCE)

# Aurora's parts the PS5 build does not use (as the desktop build)
set(AURORA_ENABLE_DVD OFF CACHE BOOL "" FORCE)
set(AURORA_ENABLE_THP OFF CACHE BOOL "" FORCE)
set(AURORA_ENABLE_CARD OFF CACHE BOOL "" FORCE)
set(AURORA_ENABLE_RMLUI OFF CACHE BOOL "" FORCE)
set(AURORA_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(AURORA_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)

# The game and the runtime: the toolchain's -march=znver2 (R2_ARCH would add x86-64-v3 after it)
set(R2_ARCH "" CACHE STRING "" FORCE)
