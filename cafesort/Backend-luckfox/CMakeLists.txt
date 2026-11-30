cmake_minimum_required(VERSION 3.16)
project(cafesort C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

find_package(Threads REQUIRED)

add_library(cafesort_core STATIC
    src/core/frame_queue.c
    src/core/config.c
    src/core/latest.c
    src/net/frame_proto.c
    src/npu/jpeg_decode.c
    src/npu/runtime_candidates.c
    src/npu/yolo26_post.c
    src/util/log.c
    src/util/buffers.c
)

target_include_directories(cafesort_core PUBLIC src third_party)
target_compile_options(cafesort_core PRIVATE
    -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
)
target_link_libraries(cafesort_core PUBLIC Threads::Threads)
if(NOT WIN32)
    target_link_libraries(cafesort_core PUBLIC m)
endif()

if(NOT WIN32)
    add_library(cafesort_net STATIC
        src/net/tcp_server.c
        src/util/time_util.c
    )
    target_include_directories(cafesort_net PUBLIC src)
    target_compile_options(cafesort_net PRIVATE
        -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
    )
    target_link_libraries(cafesort_net PUBLIC cafesort_core Threads::Threads)

    add_library(cafesort_hal STATIC
        src/hal/gpio.c
        src/hal/ir.c
        src/hal/pwm.c
        src/hal/leds.c
        src/hal/buzzer.c
        src/hal/hx711.c
        src/hal/dht.c
        src/core/motor.c
        src/core/sensors.c
        src/core/control.c
        src/io_test.c
        src/telemetry/http_client.c
        src/telemetry/telemetry.c
    )
    target_include_directories(cafesort_hal PUBLIC src)
    target_compile_options(cafesort_hal PRIVATE
        -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
    )
    target_link_libraries(cafesort_hal PUBLIC Threads::Threads rt)
endif()

if(CMAKE_CROSSCOMPILING)
    add_executable(cafesort
        src/main.c
        src/core/serve.c
        src/core/run.c
        src/npu/rknn_engine.c
    )
    target_include_directories(cafesort PRIVATE src third_party)
    target_compile_options(cafesort PRIVATE
        -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
    )
    target_link_libraries(cafesort PRIVATE
        cafesort_core
        cafesort_net
        cafesort_hal
        Threads::Threads
        ${CMAKE_DL_LIBS}
        rt
    )
else()
    enable_testing()
    add_executable(cafesort_tests
        tests/test_runtime.c
        tests/test_proto.c
        tests/test_queue.c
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

    add_executable(test_cli tests/test_cli.c tests/test_cli_stubs.c)
    target_include_directories(test_cli PRIVATE src third_party)
    target_compile_options(test_cli PRIVATE
        -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
    )
    target_link_libraries(test_cli PRIVATE cafesort_core)
    add_test(NAME test_cli COMMAND test_cli)

    add_executable(test_config tests/test_config.c)
    target_include_directories(test_config PRIVATE src)
    target_compile_options(test_config PRIVATE
        -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
    )
    target_link_libraries(test_config PRIVATE cafesort_core)
    add_test(NAME test_config COMMAND test_config)

    add_executable(test_hal
        tests/test_hal.c
        tests/gpio_sim.c
        src/hal/ir.c
        src/hal/leds.c
        src/hal/buzzer.c
    )
    target_include_directories(test_hal PRIVATE src tests)
    target_compile_options(test_hal PRIVATE
        -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
    )
    add_test(NAME test_hal COMMAND test_hal)

    if(UNIX)
        add_executable(test_server tests/test_server.c)
        target_include_directories(test_server PRIVATE src third_party)
        target_compile_options(test_server PRIVATE
            -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
        )
        target_link_libraries(test_server PRIVATE cafesort_net Threads::Threads)
        add_test(NAME test_server COMMAND test_server)

        add_executable(test_pwm
            tests/test_pwm.c
            tests/gpio_sim.c
            src/hal/pwm.c
        )
        target_include_directories(test_pwm PRIVATE src tests)
        target_compile_options(test_pwm PRIVATE
            -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
            -DCAFESORT_SIM_PTHREAD
        )
        target_link_libraries(test_pwm PRIVATE Threads::Threads rt)
        add_test(NAME test_pwm COMMAND test_pwm)

        add_executable(test_motor
            tests/test_motor.c
            tests/gpio_sim.c
            src/core/motor.c
        )
        target_include_directories(test_motor PRIVATE src tests)
        target_compile_options(test_motor PRIVATE
            -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
            -DCAFESORT_SIM_PTHREAD
        )
        target_link_libraries(test_motor PRIVATE Threads::Threads rt)
        add_test(NAME test_motor COMMAND test_motor)

        add_executable(test_hx711
            tests/test_hx711.c
            tests/gpio_sim.c
            src/hal/hx711.c
        )
        target_include_directories(test_hx711 PRIVATE src tests)
        target_compile_options(test_hx711 PRIVATE
            -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
            -DCAFESORT_SIM_PTHREAD
        )
        target_link_libraries(test_hx711 PRIVATE m rt)
        add_test(NAME test_hx711 COMMAND test_hx711)

        add_executable(test_control
            tests/test_control.c
            tests/gpio_sim.c
            src/core/control.c
            src/core/motor.c
            src/core/sensors.c
            src/core/config.c
            src/core/latest.c
            src/hal/pwm.c
            src/hal/ir.c
            src/hal/leds.c
            src/hal/buzzer.c
            src/hal/hx711.c
            src/hal/dht.c
            src/util/log.c
            src/util/time_util.c
            src/telemetry/http_client.c
            src/telemetry/telemetry.c
        )
        target_include_directories(test_control PRIVATE src tests)
        target_compile_options(test_control PRIVATE
            -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
            -DCAFESORT_SIM_PTHREAD
        )
        target_link_options(test_control PRIVATE
            -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc
        )
        target_link_libraries(test_control PRIVATE Threads::Threads m rt)
        add_test(NAME test_control COMMAND test_control)

        add_executable(test_telemetry
            tests/test_telemetry.c
            src/telemetry/http_client.c
            src/telemetry/telemetry.c
        )
        target_include_directories(test_telemetry PRIVATE src)
        target_compile_options(test_telemetry PRIVATE
            -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
        )
        target_link_libraries(test_telemetry PRIVATE Threads::Threads m rt)
        add_test(NAME test_telemetry COMMAND test_telemetry)

        add_executable(test_integration tests/test_integration.c)
        target_include_directories(test_integration PRIVATE src third_party)
        target_compile_options(test_integration PRIVATE
            -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
        )
        target_link_libraries(test_integration PRIVATE cafesort_core Threads::Threads)
        add_test(NAME test_integration COMMAND test_integration)

        add_library(fake_rknn SHARED tests/fake_rknn/fake_rknn.c)
        target_include_directories(fake_rknn PRIVATE third_party)
        target_compile_options(fake_rknn PRIVATE
            -Wall -Wextra -O2 -fPIC
        )

        add_executable(test_close
            tests/test_close.c
            src/npu/rknn_engine.c
            src/npu/runtime_candidates.c
            src/npu/yolo26_post.c
            src/util/log.c
            src/util/time_util.c
        )
        target_include_directories(test_close PRIVATE src third_party)
        target_compile_options(test_close PRIVATE
            -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
        )
        target_link_libraries(test_close PRIVATE
            ${CMAKE_DL_LIBS} m rt Threads::Threads
        )
        add_dependencies(test_close fake_rknn)
        add_test(
            NAME test_close
            COMMAND test_close
                $<TARGET_FILE:fake_rknn>
                "${CMAKE_SOURCE_DIR}/tests/fixtures/fake.rknn"
        )

        add_executable(cafesort_tests_asan
            tests/test_close.c
            src/npu/rknn_engine.c
            src/npu/runtime_candidates.c
            src/npu/yolo26_post.c
            src/util/log.c
            src/util/time_util.c
        )
        target_include_directories(cafesort_tests_asan PRIVATE src third_party)
        target_compile_options(cafesort_tests_asan PRIVATE
            -Wall -Wextra -O1 -g -D_POSIX_C_SOURCE=200809L
            -fsanitize=address,leak -fno-omit-frame-pointer
        )
        target_link_options(cafesort_tests_asan PRIVATE
            -fsanitize=address,leak
        )
        target_link_libraries(cafesort_tests_asan PRIVATE
            ${CMAKE_DL_LIBS} m rt Threads::Threads
        )
        add_dependencies(cafesort_tests_asan fake_rknn)
        add_test(
            NAME cafesort_tests_asan
            COMMAND cafesort_tests_asan
                $<TARGET_FILE:fake_rknn>
                "${CMAKE_SOURCE_DIR}/tests/fixtures/fake.rknn"
        )
        set_tests_properties(cafesort_tests_asan PROPERTIES
            ENVIRONMENT "ASAN_OPTIONS=detect_leaks=1"
        )

        add_executable(test_serve
            src/core/serve.c
            tests/test_serve.c
            tests/test_serve_stubs.c
        )
        target_include_directories(test_serve PRIVATE src third_party)
        target_compile_options(test_serve PRIVATE
            -Wall -Wextra -O2 -D_POSIX_C_SOURCE=200809L
        )
        target_link_libraries(test_serve PRIVATE cafesort_net Threads::Threads)
        target_link_options(test_serve PRIVATE -Wl,--wrap=malloc)
        add_test(
            NAME test_serve
            COMMAND test_serve
                "${CMAKE_SOURCE_DIR}/tests/fixtures/bean_train_640.jpg"
        )
    endif()
endif()
