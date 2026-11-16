# ESP-IDF's esp_hid component, with src/nimble_hidh.c taken from ESP-IDF
# v6.1.1 when building with v6.1.
#
# In v6.1 the NimBLE HID host skips every characteristic of the HID service
# (a misplaced brace in read_device_services, from the commit "Address
# review comments for hidd / hidh code"), so a keyboard opens with no
# reports and none of its keys arrive. v6.1.1 fixes it ("Fix nimble HID
# service discovery"). Everything but that one file is IDF's own; with any
# other IDF version this builds IDF's file, and the folder can go once the
# project moves past v6.1.
idf_build_get_property(target IDF_TARGET)

if(${target} STREQUAL "linux")
    return()
endif()

set(idf_hid "$ENV{IDF_PATH}/components/esp_hid")

set(srcs "${idf_hid}/src/esp_hidd.c"
         "${idf_hid}/src/esp_hidh.c"
         "${idf_hid}/src/esp_hid_common.c")

if(CONFIG_BT_ENABLED)
    if(CONFIG_BT_BLUEDROID_ENABLED)
        list(APPEND srcs
             "${idf_hid}/src/ble_hidd.c"
             "${idf_hid}/src/ble_hidh.c"
             "${idf_hid}/src/bt_hidh.c"
             "${idf_hid}/src/bt_hidd.c")
    endif()
    if(CONFIG_BT_NIMBLE_ENABLED)
        list(APPEND srcs "${idf_hid}/src/nimble_hidd.c")
        if("${IDF_VERSION_MAJOR}.${IDF_VERSION_MINOR}.${IDF_VERSION_PATCH}" STREQUAL "6.1.0")
            list(APPEND srcs "src/nimble_hidh.c")
        else()
            list(APPEND srcs "${idf_hid}/src/nimble_hidh.c")
        endif()
    endif()
endif()

idf_component_register(SRCS "${srcs}"
                       INCLUDE_DIRS "${idf_hid}/include"
                       PRIV_INCLUDE_DIRS "${idf_hid}/private"
                       REQUIRES esp_event bt)

target_compile_options(${COMPONENT_LIB} PRIVATE "-Wno-format")
