#include "button_input.h"

#include <stdint.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "input_manager.h"

#if CONFIG_AIWATCH_BUTTON_ENABLE

static const char *TAG = "aiwatch.button";

#define BUTTON_SCAN_PERIOD_MS 20
#define BUTTON_DEBOUNCE_MS    30

#ifdef CONFIG_AIWATCH_BUTTON_ACTIVE_LOW
#define AIWATCH_BUTTON_ACTIVE_LOW 1
#else
#define AIWATCH_BUTTON_ACTIVE_LOW 0
#endif

typedef struct {
    input_action_t action;
    int gpio;
    bool is_voice;

    int last_raw_level;
    int stable_level;
    TickType_t last_change_tick;
    TickType_t press_start_tick;
    bool pressed;
    bool long_sent;
} button_state_t;

static bool level_is_pressed(int level)
{
    return AIWATCH_BUTTON_ACTIVE_LOW ? level == 0 : level == 1;
}

static void button_task(void *arg)
{
    button_state_t *buttons = (button_state_t *)arg;
    const size_t count = 3;
    const TickType_t debounce_ticks = pdMS_TO_TICKS(BUTTON_DEBOUNCE_MS);
    const TickType_t long_press_ticks = pdMS_TO_TICKS(CONFIG_AIWATCH_BUTTON_LONG_PRESS_MS);

    while (true) {
        TickType_t now = xTaskGetTickCount();

        for (size_t i = 0; i < count; ++i) {
            button_state_t *button = &buttons[i];
            if (button->gpio < 0) {
                continue;
            }

            int raw = gpio_get_level(button->gpio);
            if (raw != button->last_raw_level) {
                button->last_raw_level = raw;
                button->last_change_tick = now;
            }

            if ((now - button->last_change_tick) < debounce_ticks ||
                button->stable_level == button->last_raw_level) {
                // Still bouncing or no stable edge. Long-press timing can still
                // advance once the press has been accepted.
            } else {
                button->stable_level = button->last_raw_level;
                bool pressed = level_is_pressed(button->stable_level);

                if (pressed && !button->pressed) {
                    button->pressed = true;
                    button->long_sent = false;
                    button->press_start_tick = now;
                    input_manager_post(button->action, INPUT_PHASE_PRESS,
                                       INPUT_APP_NONE);
                } else if (!pressed && button->pressed) {
                    if (button->is_voice) {
                        // Voice uses hold-to-talk: release always ends listening.
                        input_manager_post(button->action, INPUT_PHASE_RELEASE,
                                           INPUT_APP_NONE);
                    } else if (!button->long_sent) {
                        input_manager_post(button->action, INPUT_PHASE_SHORT,
                                           INPUT_APP_NONE);
                    }
                    button->pressed = false;
                }
            }

            if (button->pressed && !button->is_voice && !button->long_sent &&
                (now - button->press_start_tick) >= long_press_ticks) {
                button->long_sent = true;
                input_manager_post(button->action, INPUT_PHASE_LONG,
                                   INPUT_APP_NONE);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(BUTTON_SCAN_PERIOD_MS));
    }
}

static bool configure_button(button_state_t *button, input_action_t action,
                             int gpio, bool is_voice)
{
    button->action = action;
    button->gpio = gpio;
    button->is_voice = is_voice;
    button->last_raw_level = 1;
    button->stable_level = 1;
    button->last_change_tick = xTaskGetTickCount();
    button->press_start_tick = 0;
    button->pressed = false;
    button->long_sent = false;

    if (gpio < 0) {
        return false;
    }

    gpio_config_t config = {
        .pin_bit_mask = 1ULL << (uint32_t)gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = AIWATCH_BUTTON_ACTIVE_LOW ? GPIO_PULLUP_ENABLE
                                                : GPIO_PULLUP_DISABLE,
        .pull_down_en = AIWATCH_BUTTON_ACTIVE_LOW ? GPIO_PULLDOWN_DISABLE
                                                  : GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    esp_err_t err = gpio_config(&config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "GPIO %d config failed: %s", gpio, esp_err_to_name(err));
        button->gpio = -1;
        return false;
    }

    int level = gpio_get_level(gpio);
    button->last_raw_level = level;
    button->stable_level = level;
    ESP_LOGI(TAG, "%s button ready on GPIO %d",
             action == INPUT_ACTION_BACK ? "BACK" :
             action == INPUT_ACTION_HOME ? "HOME" : "VOICE", gpio);
    return true;
}

bool button_input_init(void)
{
    static button_state_t buttons[3];
    int configured = 0;

    configured += configure_button(&buttons[0], INPUT_ACTION_BACK,
                                   CONFIG_AIWATCH_BUTTON_BACK_GPIO, false);
    configured += configure_button(&buttons[1], INPUT_ACTION_HOME,
                                   CONFIG_AIWATCH_BUTTON_HOME_GPIO, false);
    configured += configure_button(&buttons[2], INPUT_ACTION_VOICE,
                                   CONFIG_AIWATCH_BUTTON_VOICE_GPIO, true);

    if (configured == 0) {
        ESP_LOGI(TAG, "no physical button GPIOs configured; virtual input only");
        return true;
    }

    BaseType_t result = xTaskCreate(button_task, "aiwatch_buttons", 3072,
                                    buttons, 4, NULL);
    if (result != pdPASS) {
        ESP_LOGE(TAG, "failed to create button scan task");
        return false;
    }

    return true;
}

#else

bool button_input_init(void)
{
    return true;
}

#endif
