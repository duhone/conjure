block()

set(root "${CMAKE_CURRENT_LIST_DIR}/..")

set(CR_INTERFACE_HEADERS
)

set(CR_INTERFACE_MODULES
)

set(CR_IMPLEMENTATION
    ${root}/source/main.cpp
)

set(CR_BUILD_FILES
    ${root}/build/build.cmake
)

set(CR_SCHEMA_FILES
)

set(CR_GENERATED_FILES
)

set(CR_TEST_FILES
)

add_executable(ImageUpscaler)
settingsCR(ImageUpscaler)

target_link_libraries(ImageUpscaler
	cli11
	engine
	simdjson
	stb
	stb_image_resize
	webp_encode
)

set_property(TARGET ImageUpscaler APPEND PROPERTY FOLDER Tools)

endblock()
