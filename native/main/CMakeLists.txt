idf_component_register(SRCS "main.c" "control.c" "trainer.c" INCLUDE_DIRS "." REQUIRES esp_driver_spi esp_driver_gpio bt nvs_flash esp_timer)
if(XXPRO_RADIO_ONLY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CONFIG_XXPRO_RADIO_TEST=1)
endif()
