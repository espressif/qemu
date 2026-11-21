cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmakev2/idf.cmake)

project(esp_qemu_firmware_tests C CXX ASM)

idf_project_init()

set(DEFAULT_COMPONENTS esptool_py freertos esp_system log)
idf_build_get_property(extra_default_components PROJECT_DEFAULT_EXTRA_COMPONENTS)
if(extra_default_components)
    list(APPEND DEFAULT_COMPONENTS ${extra_default_components})
    list(REMOVE_DUPLICATES DEFAULT_COMPONENTS)
endif()

# Extract built-in component dependencies and compile_options from an optional
# idf-build-file: YAML block comment so standalone .c files do not duplicate them
# in a separate <test>.cmake file.
function(_esp_tests_parse_frontmatter src_file out_components out_compile_options)
    set(parsed_components)
    set(parsed_options)

    file(READ "${src_file}" content)
    if(content MATCHES "/\\*([^*]|\\*[^/])*idf-build-file:([^*]|\\*[^/])*\\*/")
        set(block "${CMAKE_MATCH_0}")
        string(REGEX REPLACE "^.*/\\*" "" block "${block}")
        string(REGEX REPLACE "\\*/.*$" "" block "${block}")
        string(REPLACE ";" "\\;" block "${block}")
        string(REGEX REPLACE "\r?\n" ";" lines "${block}")

        set(section "")
        foreach(line IN LISTS lines)
            if(line MATCHES "^[ \t]*dependencies:[ \t]*$")
                set(section "dependencies")
            elseif(line MATCHES "^[ \t]*compile_options:[ \t]*$")
                set(section "compile_options")
            elseif(line MATCHES "^[ \t]*[A-Za-z0-9_-]+:[ \t]*")
                set(section "")
            elseif(section STREQUAL "dependencies" AND line MATCHES "^[ \t]*-[ \t]*([A-Za-z0-9_.-]+)[ \t]*$")
                list(APPEND parsed_components "${CMAKE_MATCH_1}")
            elseif(section STREQUAL "compile_options" AND line MATCHES "^[ \t]*-[ \t]*(.+)$")
                string(STRIP "${CMAKE_MATCH_1}" opt)
                string(REGEX REPLACE "^[\"'](.*)[\"']$" "\\1" opt "${opt}")
                list(APPEND parsed_options "${opt}")
            endif()
        endforeach()
    endif()

    set(${out_components} ${parsed_components} PARENT_SCOPE)
    set(${out_compile_options} ${parsed_options} PARENT_SCOPE)
endfunction()

# Auto-discover standalone app_main() test files; optional <test>.cmake files
# may add TEST_COMPONENTS, TEST_EXTRA_SOURCES, TEST_COMPILE_OPTIONS, or TEST_SKIP.
file(GLOB TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.c")
list(SORT TEST_SOURCES)

set(ALL_BIN_TARGETS)
set(FIRST_APP TRUE)

foreach(test_src IN LISTS TEST_SOURCES)
    get_filename_component(test_name "${test_src}" NAME_WE)
    set(TEST_COMPONENTS)
    set(TEST_EXTRA_SOURCES)
    set(TEST_COMPILE_OPTIONS)
    set(TEST_SKIP FALSE)

    _esp_tests_parse_frontmatter("${test_src}" TEST_COMPONENTS TEST_COMPILE_OPTIONS)

    set(test_cmake "${CMAKE_CURRENT_SOURCE_DIR}/tests/${test_name}.cmake")
    if(EXISTS "${test_cmake}")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${test_cmake}")
        include("${test_cmake}")
    endif()

    if(TEST_SKIP)
        continue()
    endif()

    set(components ${DEFAULT_COMPONENTS} ${TEST_COMPONENTS})
    list(REMOVE_DUPLICATES components)

    idf_build_executable("${test_name}.elf"
                         COMPONENTS ${components}
                         NAME "${test_name}"
                         SUFFIX ".elf")
    target_sources("${test_name}.elf" PRIVATE "${test_src}" ${TEST_EXTRA_SOURCES})
    if(TEST_COMPILE_OPTIONS)
        target_compile_options("${test_name}.elf" PRIVATE ${TEST_COMPILE_OPTIONS})
    endif()

    idf_build_binary("${test_name}.elf"
                     OUTPUT_FILE "${CMAKE_BINARY_DIR}/${test_name}.bin"
                     TARGET "${test_name}_binary")
    list(APPEND ALL_BIN_TARGETS "${test_name}_binary")

    # Register only the first app with FLASH so flasher_args.json has a single
    # app entry at the factory offset; the test harness swaps per-test .bin files.
    if(FIRST_APP)
        idf_flash_binary("${test_name}_binary"
                         TARGET "${test_name}-flash"
                         NAME "app"
                         FLASH)
        idf_build_generate_flasher_args()
        idf_build_generate_metadata(BINARY "${test_name}_binary")
        set(FIRST_APP FALSE)
    else()
        idf_flash_binary("${test_name}_binary"
                         TARGET "${test_name}-flash"
                         NAME "${test_name}")
        idf_build_generate_metadata(BINARY "${test_name}_binary"
                                    OUTPUT_FILE "${CMAKE_BINARY_DIR}/project_description_${test_name}.json"
                                    GDBINIT_DIR "${CMAKE_BINARY_DIR}/gdbinit/${test_name}")
    endif()
endforeach()

add_custom_target(app ALL DEPENDS ${ALL_BIN_TARGETS})
