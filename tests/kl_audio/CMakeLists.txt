add_executable(test_kl_audio
    test_kl_audio.c
)

set_target_properties(test_kl_audio PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

target_link_libraries(test_kl_audio PRIVATE kl_audio)

if(UNIX AND NOT APPLE)
    target_link_libraries(test_kl_audio PRIVATE m)
endif()

target_compile_definitions(test_kl_audio PRIVATE
    KL_TEST_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

if(MSVC)
    target_compile_options(test_kl_audio PRIVATE /W4 /WX)
else()
    target_compile_options(test_kl_audio PRIVATE -Wall -Wextra -Werror)
endif()

if(WIN32)
    # Keep kl_audio.dll synchronized alongside test_kl_audio.exe whenever kl_audio rebuilds.
    add_custom_target(kl_audio_test_runtime ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:kl_audio>
            $<TARGET_FILE_DIR:test_kl_audio>
        DEPENDS kl_audio test_kl_audio
    )
endif()

add_test(NAME kl_audio_smoke COMMAND test_kl_audio)
