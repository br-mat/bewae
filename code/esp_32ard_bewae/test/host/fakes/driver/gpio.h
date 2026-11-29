#pragma once

enum gpio_num_t {
    GPIO_NUM_25 = 25,
    GPIO_NUM_26 = 26,
    GPIO_NUM_27 = 27,
    GPIO_NUM_32 = 32,
    GPIO_NUM_34 = 34,
};

int gpio_set_level(gpio_num_t pin, int level);
