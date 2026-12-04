cmake_minimum_required(VERSION 3.20)

project(libframework_native VERSION 0.1.0 LANGUAGES C)

option(KL_BUILD_TESTS "Build native C smoke tests" ON)

include(CTest)

add_subdirectory(src/kl_audio)

if(KL_BUILD_TESTS AND BUILD_TESTING)
    add_subdirectory(tests/kl_audio)
endif()
