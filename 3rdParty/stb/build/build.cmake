block()

set(root "${CMAKE_CURRENT_LIST_DIR}/..")

set(CR_INTERFACE_HEADERS
    ${root}/stb/stb_hexwave.h
    ${root}/stb/stb_image.h
    ${root}/stb/stb_image_write.h
)

set(CR_INTERFACE_MODULES
)

set(CR_IMPLEMENTATION
    ${root}/source/implementations.cpp
)

set(CR_BUILD_FILES
    ${root}/build/build.cmake
)

add_library(stb)
settings3rdParty(stb)

target_compile_definitions(stb PUBLIC)

target_include_directories(stb SYSTEM PUBLIC "${root}")

endblock()