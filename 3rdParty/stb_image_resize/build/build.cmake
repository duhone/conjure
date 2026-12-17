block()

set(root "${CMAKE_CURRENT_LIST_DIR}/..")

set(CR_INTERFACE_HEADERS
    ${root}/stb_image_resize/stb_image_resize2.h
)

set(CR_INTERFACE_MODULES
)

set(CR_IMPLEMENTATION
    ${root}/source/implementations.cpp
)

set(CR_BUILD_FILES
    ${root}/build/build.cmake
)

add_library(stb_image_resize)
settings3rdParty(stb_image_resize)

target_compile_definitions(stb_image_resize PUBLIC)

target_include_directories(stb_image_resize SYSTEM PUBLIC "${root}")

endblock()