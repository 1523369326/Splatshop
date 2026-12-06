# 纯轨迹/文件/录制逻辑可单独构建和测试，不依赖编辑器或 GPU。
add_library(camera_studio_core STATIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/camera_studio/CameraSession.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/camera_studio/CameraPathIO.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/camera_studio/CameraRecordingJob.cpp)
target_compile_features(camera_studio_core PUBLIC cxx_std_23)
target_include_directories(camera_studio_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src/camera_studio
    ${CMAKE_CURRENT_SOURCE_DIR}/libs/glm
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/libs ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(MSVC)
    target_compile_options(camera_studio_core PRIVATE /utf-8)
endif()

target_sources(${TARGET_NAME} PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src/camera_studio/CameraStudio.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/camera_studio/EditorCameraStudioHost.cpp)
target_link_libraries(${TARGET_NAME} camera_studio_core)

if(SPLATSHOP_BUILD_CAMERA_STUDIO_TESTS)
    enable_testing()
    add_executable(camera_studio_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/camera_studio/camera_studio_tests.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/camera_studio/stb_image_write_impl.cpp)
    target_link_libraries(camera_studio_tests PRIVATE camera_studio_core)
    target_include_directories(camera_studio_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/libs)
    if(MSVC)
        target_compile_options(camera_studio_tests PRIVATE /utf-8)
    endif()
    add_test(NAME camera_studio_core COMMAND camera_studio_tests)

    # 使用假宿主验证界面协调与关闭协议，不创建原生窗口或 GPU 上下文。
    add_executable(camera_studio_lifecycle_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/camera_studio/camera_studio_lifecycle_tests.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/camera_studio/stb_image_write_impl.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/src/camera_studio/CameraStudio.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/imgui/imgui.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/imgui/imgui_draw.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/imgui/imgui_tables.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/imgui/imgui_widgets.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/ImGuizmo-1.83/ImGuizmo.cpp)
    target_link_libraries(camera_studio_lifecycle_tests PRIVATE camera_studio_core)
    target_include_directories(camera_studio_lifecycle_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/libs
        ${CMAKE_CURRENT_SOURCE_DIR}/libs/imgui ${CMAKE_CURRENT_SOURCE_DIR}/libs/ImGuizmo-1.83)
    if(MSVC)
        target_compile_options(camera_studio_lifecycle_tests PRIVATE /utf-8)
    endif()
    add_test(NAME camera_studio_lifecycle COMMAND camera_studio_lifecycle_tests)
endif()
