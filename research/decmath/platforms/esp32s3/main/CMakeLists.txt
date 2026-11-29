idf_component_register(SRCS main.c bench_esp.c ../../../benchmarks/bench.c
                       REQUIRES decmath esp_timer esp_driver_usb_serial_jtag esp_driver_uart esp_system vfs)
