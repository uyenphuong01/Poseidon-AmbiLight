idf_component_register(
    SRCS "main.c" "audio_task.c" "dsp_task.c" "settings.c"
         "led_task.c" "button_task.c" "ble_task.c" "beat.c"
    INCLUDE_DIRS "."
    REQUIRES esp_driver_i2s esp_driver_gpio bt nvs_flash esp_timer)