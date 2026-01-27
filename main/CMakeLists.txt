idf_component_register(SRCS
                       "hello_world_main.c"
                       "ws2812.c"
                       PRIV_REQUIRES spi_flash
                       REQUIRES led_strip
                       INCLUDE_DIRS "")
