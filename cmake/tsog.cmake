# TSOG packages store lossless WebP attribute images in a ZIP container.
find_package(ZLIB REQUIRED)
find_package(WebP CONFIG QUIET)
if(TARGET WebP::webpdecoder)
    set(tsog_webp WebP::webpdecoder)
elseif(TARGET WebP::webp)
    set(tsog_webp WebP::webp)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(TSOG_WEBP REQUIRED IMPORTED_TARGET libwebp)
    set(tsog_webp PkgConfig::TSOG_WEBP)
endif()

add_library(tsog_core STATIC src/tsog/TsogArchive.cpp src/tsog/TsogClip.cpp)
target_include_directories(tsog_core PUBLIC src libs/glm PRIVATE libs)
target_link_libraries(tsog_core PRIVATE ZLIB::ZLIB ${tsog_webp})

# FindZLIB on Windows often exposes only an import library. Copy the runtime
# from the same installation if present so a desktop launch works outside its shell.
if(WIN32)
    find_file(TSOG_ZLIB_DLL NAMES zlib1.dll zlib.dll
        HINTS "${ZLIB_INCLUDE_DIR}/../bin" NO_DEFAULT_PATH)
endif()
function(tsog_copy_runtime target)
    if(WIN32)
        get_target_property(webp_type ${tsog_webp} TYPE)
        if(webp_type STREQUAL "SHARED_LIBRARY")
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${tsog_webp}>" "$<TARGET_FILE_DIR:${target}>")
        endif()
        if(TSOG_ZLIB_DLL)
            add_custom_command(TARGET ${target} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${TSOG_ZLIB_DLL}" "$<TARGET_FILE_DIR:${target}>")
        endif()
    endif()
endfunction()
target_sources(${TARGET_NAME} PRIVATE src/tsog/TsogSceneNode.cpp)
target_link_libraries(${TARGET_NAME} tsog_core)
tsog_copy_runtime(${TARGET_NAME})
