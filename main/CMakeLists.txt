idf_component_register(
    SRCS
        "main.c"
        "display.c"
        "config.c"
        "files.c"
        "input.c"
        "battery.c"
        "shell.c"
        "wo.c"
        "web.c"
        "web_html.c"
        "ui.c"
        "fonts.c"
        "icons.c"
        "bsp/bsp_audio.c"
        "bsp/bsp_i2c.c"
        "bsp/bsp_battery.c"
        "bsp/bsp_es8311_sleep_check.c"
        "deepseek.c"
        "ds_voice.c"
    INCLUDE_DIRS "."
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error=format-truncation)
