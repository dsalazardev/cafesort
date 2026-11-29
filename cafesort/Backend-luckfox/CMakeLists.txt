cmake_minimum_required(VERSION 3.16)
project(cafesort C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

add_library(cafesort_core STATIC
    src/npu/jpeg_decode.c
    src/npu/yolo26_post.c
    src/util/log.c
    src/util/buffers.c
)

target_include_directories(cafesort_core PUBLIC src third_party)
target_compile_options(cafesort_core PRIVATE
    -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
)
if(NOT WIN32)
    target_link_libraries(cafesort_core PUBLIC m)
endif()

if(CMAKE_CROSSCOMPILING)
    add_executable(cafesort
        src/main.c
        src/npu/rknn_engine.c
    )
    target_include_directories(cafesort PRIVATE src third_party)
    target_compile_options(cafesort PRIVATE
        -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
    )
    target_link_libraries(cafesort PRIVATE
        cafesort_core
        Threads::Threads
        ${CMAKE_DL_LIBS}
        rt
    )
else()
    enable_testing()
    add_executable(cafesort_tests
        tests/test_postprocess.c
        tests/test_nms.c
        tests/test_jpeg.c
        tests/test_runner.c
    )
    target_include_directories(cafesort_tests PRIVATE src third_party)
    target_compile_options(cafesort_tests PRIVATE
        -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
    )
    target_link_libraries(cafesort_tests PRIVATE cafesort_core)
    add_test(
        NAME cafesort_tests
        COMMAND cafesort_tests
            "${CMAKE_SOURCE_DIR}/tests/fixtures/tail_ref.json"
            "${CMAKE_SOURCE_DIR}/tests/fixtures/bean_train_640.jpg"
            "${CMAKE_SOURCE_DIR}/tests/fixtures/wrong_size.jpg"
    )
endif()
