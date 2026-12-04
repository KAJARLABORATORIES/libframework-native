find_package(Threads REQUIRED)

# Isolated third-party object target: warnings suppressed and symbols hidden so
# only explicit KL_AUDIO_API symbols from kl_audio.c are exported.
add_library(kl_audio_vendor OBJECT
    kl_audio_vendor.c
)

set_target_properties(kl_audio_vendor PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS ON
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
)

target_include_directories(kl_audio_vendor PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${PROJECT_SOURCE_DIR}/vendor/miniaudio"
    "${PROJECT_SOURCE_DIR}/vendor/stb"
)

if(MSVC)
    target_compile_options(kl_audio_vendor PRIVATE /W0)
else()
    target_compile_options(kl_audio_vendor PRIVATE -w)
endif()

# First-party shared library target with strict compiler warnings and explicit
# symbol export only.
add_library(kl_audio SHARED
    kl_audio.c
    kl_audio.h
    $<TARGET_OBJECTS:kl_audio_vendor>
)

set_target_properties(kl_audio PROPERTIES
    OUTPUT_NAME "kl_audio"
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    C_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    MACOSX_RPATH ON
    INSTALL_NAME_DIR "@rpath"
)

if(WIN32)
    set_target_properties(kl_audio PROPERTIES PREFIX "")
endif()

target_compile_definitions(kl_audio PRIVATE
    KL_AUDIO_BUILD_SHARED
    $<$<PLATFORM_ID:Linux>:_POSIX_C_SOURCE=200809L>
)

target_include_directories(kl_audio PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_include_directories(kl_audio SYSTEM PRIVATE
    "${PROJECT_SOURCE_DIR}/vendor/miniaudio"
)

if(MSVC)
    target_compile_options(kl_audio PRIVATE
        /W4
        /WX
        /external:I "${PROJECT_SOURCE_DIR}/vendor/miniaudio"
        /external:W0
    )
else()
    target_compile_options(kl_audio PRIVATE
        -Wall
        -Wextra
        -Werror
    )
endif()

if(APPLE)
    target_link_libraries(kl_audio PRIVATE
        "-framework CoreAudio"
        "-framework AudioToolbox"
        "-framework CoreFoundation"
        Threads::Threads
        m
    )
elseif(UNIX)
    target_link_libraries(kl_audio PRIVATE
        Threads::Threads
        m
        dl
    )
endif()
