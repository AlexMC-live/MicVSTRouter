cmake_minimum_required(VERSION 3.22)
project(MicVSTRouter VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Статическая среда выполнения: exe запускается без установки Visual C++ Redistributable
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Необязательно: путь к Steinberg ASIO SDK (папка, где лежат common/ и host/)
set(ASIO_SDK_DIR "" CACHE PATH "Путь к Steinberg ASIO SDK")

include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

# ------------------------------------------------------------------------------
# Сканер VST3 (отдельный процесс: если плагин падает, падает только он)
# ------------------------------------------------------------------------------
juce_add_console_app(VST3Scanner PRODUCT_NAME "VST3Scanner")

target_sources(VST3Scanner PRIVATE src/Scanner/ScannerMain.cpp)

target_compile_definitions(VST3Scanner PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_compile_options(VST3Scanner PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8>)

target_link_libraries(VST3Scanner PRIVATE
    juce::juce_audio_processors
    juce::juce_core
    juce::juce_events
    juce::juce_gui_basics)

# ------------------------------------------------------------------------------
# Основное приложение
# ------------------------------------------------------------------------------
juce_add_gui_app(MicVSTRouter PRODUCT_NAME "MicVSTRouter")

target_sources(MicVSTRouter PRIVATE
    src/Main.cpp
    src/Core/Text.h
    src/Core/LockFreeStructures.h
    src/Audio/DeviceSelector.h
    src/Audio/DeviceSelector.cpp
    src/Audio/AudioEngine.h
    src/Audio/AudioEngine.cpp
    src/Audio/MonitorOutput.h
    src/Audio/MonitorOutput.cpp
    src/Plugins/PluginHost.h
    src/Plugins/PluginHost.cpp
    src/Plugins/ChainManager.h
    src/Plugins/ChainManager.cpp
    src/Presets/PresetManager.h
    src/Presets/PresetManager.cpp
    src/UI/SystemTrayAndHotkeys.h
    src/UI/SystemTrayAndHotkeys.cpp
    src/UI/MeterComponent.h
    src/UI/PluginChainList.h
    src/UI/PluginChainList.cpp
    src/UI/MainComponent.h
    src/UI/MainComponent.cpp)

target_include_directories(MicVSTRouter PRIVATE src)

set(ENABLE_ASIO_FLAG 0)
if(ASIO_SDK_DIR AND EXISTS "${ASIO_SDK_DIR}/common/iasiodrv.h")
    message(STATUS "ASIO SDK найден: ${ASIO_SDK_DIR}")
    set(ENABLE_ASIO_FLAG 1)
    target_include_directories(MicVSTRouter PRIVATE
        "${ASIO_SDK_DIR}/common"
        "${ASIO_SDK_DIR}/host"
        "${ASIO_SDK_DIR}/host/pc")
else()
    message(STATUS "ASIO SDK не задан: сборка с WASAPI (Shared + Exclusive)")
endif()

target_compile_definitions(MicVSTRouter PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_WASAPI=1
    JUCE_WASAPI_EXCLUSIVE=1
    JUCE_DIRECTSOUND=0
    JUCE_ASIO=${ENABLE_ASIO_FLAG}
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)

target_compile_options(MicVSTRouter PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/utf-8 /MP>)

target_link_libraries(MicVSTRouter PRIVATE
    juce::juce_audio_basics
    juce::juce_audio_devices
    juce::juce_audio_processors
    juce::juce_core
    juce::juce_data_structures
    juce::juce_events
    juce::juce_graphics
    juce::juce_gui_basics
    juce::juce_gui_extra)

# VST3Scanner.exe должен лежать рядом с MicVSTRouter.exe
add_dependencies(MicVSTRouter VST3Scanner)
add_custom_command(TARGET MicVSTRouter POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:VST3Scanner>
        $<TARGET_FILE_DIR:MicVSTRouter>)
