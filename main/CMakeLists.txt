if(IDF_VERSION_MAJOR GREATER_EQUAL 6)
    set(aiwatch_platform_requires
        esp_driver_gpio
        esp_driver_spi
        esp_driver_i2c
    )
else()
    set(aiwatch_platform_requires driver json)
endif()

idf_component_register(
    SRCS
        "main.c"
        "watch_ui.c"
        "lvgl_port.c"
        "input_manager.c"
        "navigator.c"
        "input_remote.c"
        "touch_input.c"
        "button_input.c"
    INCLUDE_DIRS "."
    REQUIRES
        esp_http_client
        esp_wifi
        esp_event
        esp_netif
        esp_eth
        nvs_flash
        esp_timer
        esp_lcd
        esp_lcd_qemu_rgb
        esp_lcd_touch
        esp_lcd_touch_cst816s
        esp_lcd_touch_ft5x06
        esp_driver_ledc
        ${aiwatch_platform_requires}
)
