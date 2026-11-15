idf_component_register(
  SRCS main.c hal_display.c hal_keys.c hal_system.c
  INCLUDE_DIRS .
  REQUIRES e200core esp_timer heap freertos log
  # The core calls the e200_hal_* functions defined here, and it links after
  # this component, so keep every object.
  WHOLE_ARCHIVE)

target_compile_options(${COMPONENT_LIB} PRIVATE
  -std=gnu11 -Wextra -Wshadow -Wconversion -Wno-sign-conversion)
