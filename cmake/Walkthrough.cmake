find_package(Git REQUIRED)
set(anima_default_tools "$ENV{LUDUS_TOOLS}")
if(anima_default_tools STREQUAL "")
    cmake_path(SET anima_default_tools NORMALIZE "${PROJECT_SOURCE_DIR}/../../..")
endif()
set(ANIMA_LUDUS_TOOLS "${anima_default_tools}" CACHE PATH "Ludus Git checkout containing the installed SDK revision")

# Reuse the matching Ludus player's scene decoder and collision setup by reference.
# They currently ship as player source, without an SDK target.
set(anima_bridge "${CMAKE_CURRENT_BINARY_DIR}/ludus-player-${Ludus_SOURCE_REVISION}")
set(anima_player "${anima_bridge}/apps/first_person_player")
if(NOT EXISTS "${anima_bridge}/ready")
    file(MAKE_DIRECTORY "${anima_bridge}")
    set(anima_archive "${anima_bridge}/player.tar")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -C "${ANIMA_LUDUS_TOOLS}" archive -o "${anima_archive}"
            "${Ludus_SOURCE_REVISION}" apps/first_person_player
        COMMAND_ERROR_IS_FATAL ANY)
    file(ARCHIVE_EXTRACT INPUT "${anima_archive}" DESTINATION "${anima_bridge}")
    file(REMOVE "${anima_archive}")
    file(TOUCH "${anima_bridge}/ready")
endif()

if(NOT DEFINED CMAKE_OBJCXX_COMPILER)
    set(CMAKE_OBJCXX_COMPILER "${CMAKE_CXX_COMPILER}")
endif()
set(CMAKE_OBJCXX_FLAGS_INIT "${CMAKE_CXX_FLAGS}")
enable_language(OBJCXX)
add_executable(anima-walkthrough src/walkthrough.cpp src/walkthrough_presenter.cpp src/walkthrough_flashlight.cpp src/door_prompt.mm
    "${anima_player}/playable_snapshot.cpp"
    "${anima_player}/player_scene.cpp")
set_target_properties(anima-walkthrough PROPERTIES OBJCXX_STANDARD 23 OBJCXX_STANDARD_REQUIRED YES OBJCXX_EXTENSIONS NO)
target_include_directories(anima-walkthrough PRIVATE "${anima_player}")
target_compile_options(anima-walkthrough PRIVATE -Wall -Wextra -Wpedantic -Werror
    "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
target_link_libraries(anima-walkthrough PRIVATE anima_audio Ludus::GameplayTraversal Ludus::GameplayCamera Ludus::GameplayWeather
    Ludus::GraphicsRenderer Ludus::SceneFormat Ludus::Resources Ludus::FoundationParsingJson Ludus::Content
    Ludus::FoundationFilesystem Ludus::FoundationStrings Ludus::FoundationTime Ludus::FoundationThreading Ludus::Input Ludus::Platform
    "-framework AppKit")
ludus_apply_app_policy(anima-walkthrough)

set(LUDUS_SLANG_COMPILER "${ANIMA_LUDUS_TOOLS}/out/shader-tools/slang/bin/slangc" CACHE FILEPATH "Host Slang compiler")
set(LUDUS_SPIRV_CROSS "${ANIMA_LUDUS_TOOLS}/out/shader-tools/spirv-cross/bin/spirv-cross" CACHE FILEPATH "Host SPIRV-Cross")
ludus_compile_renderer_shaders(TARGET anima-walkthrough SHADERS renderer_flat renderer_composite renderer_overlay)
cmake_path(GET Ludus_SDK_MANIFEST PARENT_PATH anima_sdk_content)
ludus_compile_render_graph(TARGET anima-walkthrough NAME player_raster
    MANIFEST "${anima_sdk_content}/render-graphs/default/main.lushader.json")
