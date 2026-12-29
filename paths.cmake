get_filename_component(source_root "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
if(DEFINED ENV{HOME} AND NOT "$ENV{HOME}" STREQUAL "")
    add_compile_options("-ffile-prefix-map=$ENV{HOME}=/home/builder")
endif()
add_compile_options("-ffile-prefix-map=${source_root}=/src"
                    "-ffile-prefix-map=${CMAKE_BINARY_DIR}=/build")
