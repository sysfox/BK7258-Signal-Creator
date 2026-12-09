set(incs
    .
    board
    drivers
    app
)
set(srcs
    ap_main.c
    drivers/st7789_spi.c
    drivers/ad9833.c
    drivers/mcp4725.c
    app/input_monitor.c
    app/ui_gfx.c
    app/ui_app.c
)

armino_component_register(
    SRCS "${srcs}"
    INCLUDE_DIRS "${incs}"
)
