# External directories
set(FFMPEG_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/ffmpeg-7.0.1")

set(FFMPEG_LIBS
    "${FFMPEG_OUT_DIR}/libavformat/libavformat.a"
    "${FFMPEG_OUT_DIR}/libavcodec/libavcodec.a"
    "${FFMPEG_OUT_DIR}/libavutil/libavutil.a"
    "${FFMPEG_OUT_DIR}/libswresample/libswresample.a"
    "${FFMPEG_OUT_DIR}/libswscale/libswscale.a"
)

message(STATUS "Configuring ffmpeg")
file(MAKE_DIRECTORY ${FFMPEG_OUT_DIR})
set(FFMPEG_TAR_PATH "${CMAKE_CURRENT_SOURCE_DIR}/ffmpeg-7.0.1.tar.bz2")
file(ARCHIVE_EXTRACT INPUT "${FFMPEG_TAR_PATH}" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")
file(REMOVE ${FFMPEG_OUT_DIR}/VERSION) # Causes problems, because there is some header somewhere named just <version>

set(_GENERATOR_PLATFORM "${CMAKE_GENERATOR_PLATFORM}")
if(NOT _GENERATOR_PLATFORM)
    set(_GENERATOR_PLATFORM "none")
endif()

set(_CC_LAUNCHER "${CMAKE_C_COMPILER_LAUNCHER}")
if(NOT _CC_LAUNCHER)
    set(_CC_LAUNCHER "none")
endif()

set(_OSX_DEPLOYMENT_TARGET "${CMAKE_OSX_DEPLOYMENT_TARGET}")
if(NOT _OSX_DEPLOYMENT_TARGET)
    set(_OSX_DEPLOYMENT_TARGET "none")
endif()

set(_OSX_SYSROOT "${CMAKE_OSX_SYSROOT}")
if(NOT _OSX_SYSROOT)
    set(_OSX_SYSROOT "none")
endif()

add_custom_command(
    OUTPUT ${FFMPEG_LIBS}
    COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/build_ffmpeg.sh" "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SYSTEM_NAME}" "${_GENERATOR_PLATFORM}" "${_CC_LAUNCHER}" "${_OSX_DEPLOYMENT_TARGET}" "${_OSX_SYSROOT}"
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    COMMENT "Building FFmpeg libraries..."
    VERBATIM
)

# Define the custom target that depends on the FFmpeg build
add_custom_target(
    ffmpeg_deps
    ALL
    DEPENDS ${FFMPEG_LIBS}
)

if(UNIX AND NOT EMSCRIPTEN)
list(APPEND FFMPEG_LIBS z)
endif()

file(TOUCH ${CMAKE_CURRENT_BINARY_DIR}/null.c)
add_library(ffmpeg STATIC ${CMAKE_CURRENT_BINARY_DIR}/null.c)
target_link_libraries(ffmpeg PUBLIC ${FFMPEG_LIBS})
if(EMSCRIPTEN)
    target_compile_options(ffmpeg INTERFACE --use-port=zlib)
    target_link_options(ffmpeg INTERFACE --use-port=zlib)
endif()
target_include_directories(ffmpeg INTERFACE ${FFMPEG_OUT_DIR})
add_dependencies(ffmpeg ffmpeg_deps)

if(APPLE)
    target_link_libraries(ffmpeg INTERFACE "-framework CoreFoundation" "-framework Security" "-framework AudioToolbox")
endif()

if(WIN32)
    target_link_libraries(ffmpeg PUBLIC bcrypt ws2_32 secur32)
endif()

# Clean up
add_custom_target(clean_ffmpeg
    COMMAND rm -rf ${FFMPEG_DIR}
    COMMAND rm -f *.d_*
    COMMAND rm -f *.pd_*
)
