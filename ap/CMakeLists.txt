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
    drivers/ble_gatt_uart.c
    app/input_monitor.c
    app/ui_gfx.c
    app/ui_app.c
    app/sig_proto.c
    app/ble_proto_service.c
)

armino_component_register(
    SRCS "${srcs}"
    INCLUDE_DIRS "${incs}"
)
