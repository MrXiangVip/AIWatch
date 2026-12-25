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
        "main.cpp"
        "application.cpp"
        "apps/heart/heart_app.cpp"
        "apps/steps/steps_app.cpp"
        "apps/weather/weather_app.cpp"
        "apps/settings/settings_app.cpp"
        "framework/app/app_registry.cpp"
        "framework/app/app_host.cpp"
        "framework/services/watch_state_service.cpp"
        "framework/services/location_service.cpp"
        "framework/services/weather_service.cpp"
        "framework/ui/widgets.cpp"
        "framework/ui/toast.cpp"
        "system_ui/system_ui.cpp"
        "framework/navigation/navigator.cpp"
        "platform/display.cpp"
        "platform/touch_input.cpp"
        "platform/button_input.cpp"
        "framework/input/input_queue.cpp"
        "network/remote_input.cpp"
        "network/network_manager.cpp"
        "network/watch_client.cpp"
        "network/location_client.cpp"
        "network/weather_client.cpp"
    INCLUDE_DIRS "."
    REQUIRES
        esp_http_client
        esp_wifi
        esp_event
        esp_netif
        esp_eth
        nvs_flash
        esp_timer
        mbedtls
        mqtt
        esp_lcd
        esp_lcd_qemu_rgb
        esp_lcd_touch
        esp_lcd_touch_cst816s
        esp_lcd_touch_ft5x06
        esp_driver_ledc
        ${aiwatch_platform_requires}
)

if(CONFIG_AIWATCH_MQCHAT_ENABLE)
    target_sources(${COMPONENT_LIB} PRIVATE
        "apps/mqchat/mqchat_app.cpp"
        "apps/mqchat/fonts/mqchat_font.cpp"
        "network/mqchat/protocol.cpp"
        "network/mqchat/transport.cpp"
        "network/mqchat/session.cpp"
        "storage/mqchat/store.cpp")
endif()

if(CONFIG_AIWATCH_MQCHAT_PROBE)
    target_sources(${COMPONENT_LIB} PRIVATE "network/mqchat/probe.cpp")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${PROJECT_DIR}/.tmp/mqchat")
endif()

# Keep the firmware portable across supported ESP-IDF toolchains.
set_target_properties(${COMPONENT_LIB} PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED YES
    CXX_EXTENSIONS NO
)

# IDF also injects a language flag through directory options. Source options
# come last, so SDK defaults cannot silently override the firmware's C++17.
get_target_property(aiwatch_sources ${COMPONENT_LIB} SOURCES)
set_property(SOURCE ${aiwatch_sources} APPEND PROPERTY COMPILE_OPTIONS "-std=c++17")
