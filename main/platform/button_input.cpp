#include "platform/button_input.hpp"
#include "esp_log.h"
#include "freertos/task.h"

namespace aiwatch {

#if CONFIG_AIWATCH_BUTTON_ENABLE

static const char *TAG = "aiwatch.button";

static constexpr unsigned BUTTON_SCAN_PERIOD_MS = 20;
static constexpr unsigned BUTTON_DEBOUNCE_MS = 30;

#ifdef CONFIG_AIWATCH_BUTTON_ACTIVE_LOW
#define AIWATCH_BUTTON_ACTIVE_LOW 1
#else
#define AIWATCH_BUTTON_ACTIVE_LOW 0
#endif

bool ButtonInput::levelIsPressed(int level)
{
    return AIWATCH_BUTTON_ACTIVE_LOW ? level == 0 : level == 1;
}

void ButtonInput::taskEntry(void *arg)
{
    auto& self = *static_cast<ButtonInput*>(arg);
    auto& buttons = self.buttons_;
    const size_t count = 3;
    const TickType_t debounce_ticks = pdMS_TO_TICKS(BUTTON_DEBOUNCE_MS);
    const TickType_t long_press_ticks = pdMS_TO_TICKS(CONFIG_AIWATCH_BUTTON_LONG_PRESS_MS);

    while (true) {
        TickType_t now = xTaskGetTickCount();

        for (size_t i = 0; i < count; ++i) {
            ButtonState *button = &buttons[i];
            if (button->gpio < 0) {
                continue;
            }

            int raw = gpio_get_level(static_cast<gpio_num_t>(button->gpio));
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
                bool pressed = levelIsPressed(button->stable_level);

                if (pressed && !button->pressed) {
                    button->pressed = true;
                    button->long_sent = false;
                    button->press_start_tick = now;
                    self.input_.post(button->action, InputPhase::Press,
                                       AppId::None);
                } else if (!pressed && button->pressed) {
                    if (button->is_voice) {
                        // Voice uses hold-to-talk: release always ends listening.
                        self.input_.post(button->action, InputPhase::Release,
                                           AppId::None);
                    } else if (!button->long_sent) {
                        self.input_.post(button->action, InputPhase::Short,
                                           AppId::None);
                    }
                    button->pressed = false;
                }
            }

            if (button->pressed && !button->is_voice && !button->long_sent &&
                (now - button->press_start_tick) >= long_press_ticks) {
                button->long_sent = true;
                self.input_.post(button->action, InputPhase::Long,
                                   AppId::None);
            }
        }

        vTaskDelay(pdMS_TO_TICKS(BUTTON_SCAN_PERIOD_MS));
    }
}

bool ButtonInput::configureButton(ButtonState *button, InputAction action,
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

    gpio_config_t config{};
    config.pin_bit_mask = 1ULL << static_cast<uint32_t>(gpio);
    config.mode = GPIO_MODE_INPUT;
    config.pull_up_en = AIWATCH_BUTTON_ACTIVE_LOW ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE;
    config.pull_down_en = AIWATCH_BUTTON_ACTIVE_LOW ? GPIO_PULLDOWN_DISABLE : GPIO_PULLDOWN_ENABLE;
    config.intr_type = GPIO_INTR_DISABLE;
    esp_err_t err = gpio_config(&config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "GPIO %d config failed: %s", gpio, esp_err_to_name(err));
        button->gpio = -1;
        return false;
    }

    int level = gpio_get_level(static_cast<gpio_num_t>(gpio));
    button->last_raw_level = level;
    button->stable_level = level;
    ESP_LOGI(TAG, "%s button ready on GPIO %d",
             action == InputAction::Back ? "BACK" :
             action == InputAction::Home ? "HOME" : "VOICE", gpio);
    return true;
}

bool ButtonInput::init()
{
    int configured = 0;

    configured += configureButton(&buttons_[0], InputAction::Back,
                                   CONFIG_AIWATCH_BUTTON_BACK_GPIO, false);
    configured += configureButton(&buttons_[1], InputAction::Home,
                                   CONFIG_AIWATCH_BUTTON_HOME_GPIO, false);
    configured += configureButton(&buttons_[2], InputAction::Voice,
                                   CONFIG_AIWATCH_BUTTON_VOICE_GPIO, true);

    if (configured == 0) {
        ESP_LOGI(TAG, "no physical button GPIOs configured; virtual input only");
        return true;
    }

    BaseType_t result = xTaskCreate(taskEntry, "aiwatch_buttons", 3072,
                                    this, 4, nullptr);
    if (result != pdPASS) {
        ESP_LOGE(TAG, "failed to create button scan task");
        return false;
    }

    return true;
}

#else

bool ButtonInput::init()
{
    return true;
}

#endif

} // namespace aiwatch
