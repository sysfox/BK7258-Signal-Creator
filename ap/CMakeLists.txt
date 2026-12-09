set(incs
    .
    board
    drivers
    app
    assets
)
set(srcs
    ap_main.c
    drivers/st7789_spi.c
    app/input_monitor.c
    app/ui_app.c
    assets/gif_decoder.c
    assets/gif_asset.c
)

armino_component_register(
    SRCS "${srcs}"
    INCLUDE_DIRS "${incs}"
)
