# power@40000000 & clock@40000000 and acl@4001e000 & flash-controller@4001e000
# share addresses in Nordic's device tree.
list(APPEND EXTRA_DTC_FLAGS "-Wno-unique_unit_address_if_enabled")
