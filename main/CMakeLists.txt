file(GLOB SOURCES *.c *.cpp)

idf_component_register(SRCS ${SOURCES}
                       INCLUDE_DIRS "."
                       REQUIRES bt wifi_helper ota_update nvs_flash esp_event esp_ringbuf esp_driver_i2s esp_driver_dac
                       EMBED_TXTFILES ${project_dir}/data/wifi_credentials.txt)

target_compile_options(${COMPONENT_LIB} PRIVATE "-Wno-format")
