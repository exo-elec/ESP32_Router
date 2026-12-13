idf_component_register(
    SRCS "esp_ot_rcp.c"
    INCLUDE_DIRS "." "../../.."
    PRIV_REQUIRES
        driver
        nvs_flash
        openthread
        vfs
)
