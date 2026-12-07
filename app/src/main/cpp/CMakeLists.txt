cmake_minimum_required(VERSION 3.22.1)
project(qubitica LANGUAGES CXX)

add_library(qubitica_simulator STATIC
    quantum/circuit.cpp
    quantum/algorithms.cpp
    quantum/fault_tolerance.cpp
    quantum/combinatorial.cpp
    quantum/pell_regulator.cpp
    quantum/spectral.cpp
    quantum/decoders.cpp
    quantum/graph_algorithms.cpp
    quantum/estimation.cpp
    quantum/linear_systems.cpp
    quantum/protocols.cpp
    quantum/variational.cpp
    quantum/error_correction.cpp
    quantum/quantum_walks.cpp
    quantum/backend.cpp
    quantum/engine_compute.cpp
    quantum/fock_state.cpp
    quantum/encoded_gates.cpp
    quantum/state_vector.cpp
    quantum/state_vector_workers.cpp
    quantum/shot_engine.cpp
    quantum/noise_model.cpp
    quantum/stabilizer.cpp
    quantum/density_matrix.cpp
    quantum/mps.cpp
    quantum/mps_svd.cpp
)
target_include_directories(qubitica_simulator PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(qubitica_simulator PUBLIC cxx_std_17)
find_package(Threads REQUIRED)
target_link_libraries(qubitica_simulator PUBLIC Threads::Threads)
set_target_properties(qubitica_simulator PROPERTIES POSITION_INDEPENDENT_CODE ON)

option(QUBITICA_SANITIZERS "Enable ASan and UBSan for native debugging" OFF)
if(QUBITICA_SANITIZERS)
    if(MSVC OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        message(FATAL_ERROR "QUBITICA_SANITIZERS requires a compatible Clang or GCC toolchain")
    endif()
    target_compile_options(qubitica_simulator PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(qubitica_simulator INTERFACE -fsanitize=address,undefined)
    if(ANDROID AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 19
               AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 20)
        # NDK Clang 19 reproduces a vptr false positive on a standalone std::cout call.
        target_compile_options(qubitica_simulator PUBLIC -fno-sanitize=vptr)
    endif()
endif()

option(QUBITICA_ANDROID_ACCELERATION "Enable experimental Android CPU and GPU acceleration" OFF)
if(ANDROID AND QUBITICA_ANDROID_ACCELERATION)
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/quantum/engine_compute.glsl" ENGINE_COMPUTE_BODY)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS quantum/engine_compute.glsl)
    configure_file(quantum/gles_engine_source.inc.in gles_engine_source.inc @ONLY)
    target_include_directories(qubitica_simulator PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_sources(qubitica_simulator PRIVATE quantum/gpu_state_vector.cpp)
    target_compile_definitions(qubitica_simulator PUBLIC QUBITICA_ANDROID_ACCELERATION)
    target_link_libraries(qubitica_simulator PUBLIC EGL GLESv3)
endif()

option(QUBITICA_ANDROID_VULKAN "Enable the experimental Vulkan backend" OFF)
if(ANDROID AND QUBITICA_ANDROID_VULKAN)
    file(GLOB shader_compilers "${ANDROID_NDK}/shader-tools/*/glslc" "${ANDROID_NDK}/shader-tools/*/glslc.exe")
    list(LENGTH shader_compilers shader_compiler_count)
    if(NOT shader_compiler_count EQUAL 1)
        message(FATAL_ERROR "Exactly one Android NDK glslc is required for Vulkan")
    endif()
    list(GET shader_compilers 0 glslc)
    option(QUBITICA_VULKAN_FAST_PAIRS "Test specialized Vulkan pair kernels" OFF)
    if(QUBITICA_VULKAN_FAST_PAIRS)
        set(vulkan_fast_pairs 1)
    else()
        set(vulkan_fast_pairs 0)
    endif()
    set(shader_header "${CMAKE_CURRENT_BINARY_DIR}/vulkan_state_spirv.inc")
    add_custom_command(OUTPUT "${shader_header}"
        COMMAND "${glslc}" --target-env=vulkan1.0 -O -mfmt=num "-DQUBITICA_VULKAN_FAST_PAIRS=${vulkan_fast_pairs}"
                "${CMAKE_CURRENT_SOURCE_DIR}/quantum/vulkan_state.comp" -o "${shader_header}"
        DEPENDS quantum/vulkan_state.comp VERBATIM)
    set(engine_shader "${CMAKE_CURRENT_BINARY_DIR}/vulkan_engine_spirv.inc")
    add_custom_command(OUTPUT "${engine_shader}"
        COMMAND "${glslc}" --target-env=vulkan1.0 -O -mfmt=num
                "${CMAKE_CURRENT_SOURCE_DIR}/quantum/vulkan_engine.comp" -o "${engine_shader}"
        DEPENDS quantum/vulkan_engine.comp quantum/engine_compute.glsl VERBATIM)
    target_sources(qubitica_simulator PRIVATE quantum/vulkan_state_vector.cpp "${shader_header}" "${engine_shader}")
    target_include_directories(qubitica_simulator PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_compile_definitions(qubitica_simulator PUBLIC QUBITICA_ANDROID_VULKAN)
    option(QUBITICA_VULKAN_VALIDATION "Use installed Vulkan validation layers when available" OFF)
    target_compile_definitions(qubitica_simulator PRIVATE $<$<CONFIG:Debug>:QUBITICA_VULKAN_VALIDATION>)
    if(QUBITICA_VULKAN_VALIDATION)
        target_compile_definitions(qubitica_simulator PRIVATE QUBITICA_VULKAN_VALIDATION)
    endif()
    target_link_libraries(qubitica_simulator PUBLIC vulkan)
endif()

if(ANDROID)
    add_library(qubitica SHARED native-lib.cpp)
    target_link_libraries(qubitica PRIVATE qubitica_simulator)
    option(BUILD_TESTING "Build native tests for manual execution on Android" OFF)
else()
    include(CTest)
endif()

if(BUILD_TESTING)
    if(ANDROID AND QUBITICA_ANDROID_VULKAN AND QUBITICA_ANDROID_ACCELERATION)
        add_executable(qubitica_android_multi_engine_probe ../../test/reference/android_multi_engine_probe.cpp)
        target_link_libraries(qubitica_android_multi_engine_probe PRIVATE qubitica_simulator)
    endif()
    if(ANDROID AND QUBITICA_ANDROID_VULKAN)
        add_executable(qubitica_android_vulkan_probe ../../test/reference/android_vulkan_probe.cpp)
        target_link_libraries(qubitica_android_vulkan_probe PRIVATE qubitica_simulator)
    endif()
    add_executable(qubitica_simulator_tests ../../test/cpp/state_vector_test.cpp)
    target_link_libraries(qubitica_simulator_tests PRIVATE qubitica_simulator)
    if(ANDROID AND QUBITICA_ANDROID_ACCELERATION)
        target_compile_definitions(qubitica_simulator PUBLIC QUBITICA_GPU_TEST_FAULTS)
        add_executable(qubitica_android_egl_shutdown_probe ../../test/reference/android_egl_shutdown_probe.cpp)
        target_link_libraries(qubitica_android_egl_shutdown_probe PRIVATE qubitica_simulator)
        add_executable(qubitica_android_gpu_probe ../../test/reference/android_gpu_probe.cpp)
        target_link_libraries(qubitica_android_gpu_probe PRIVATE qubitica_simulator)
        add_executable(qubitica_android_sampling_probe ../../test/reference/android_sampling_probe.cpp)
        target_compile_features(qubitica_android_sampling_probe PRIVATE cxx_std_17)
    endif()
    if(NOT ANDROID)
        add_test(NAME qubitica_simulator_tests COMMAND qubitica_simulator_tests)
    endif()
endif()

option(QUBITICA_AER_TESTS "Enable the external host correctness fixtures" OFF)
if(QUBITICA_AER_TESTS)
    if(ANDROID OR NOT BUILD_TESTING)
        message(FATAL_ERROR "QUBITICA_AER_TESTS requires a host build with BUILD_TESTING")
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(reference_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../test/reference")
    add_executable(qubitica_reference_probe "${reference_dir}/simulator_probe.cpp")
    target_link_libraries(qubitica_reference_probe PRIVATE qubitica_simulator)
    foreach(fixture IN ITEMS aer_comparison analytic_and_noise)
        add_test(NAME "qubitica_${fixture}" COMMAND "${Python3_EXECUTABLE}"
            "${reference_dir}/${fixture}.py" "$<TARGET_FILE:qubitica_reference_probe>")
    endforeach()
endif()
