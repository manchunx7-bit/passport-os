message("78/esp_wifi_connect: IDF_VERSION_MAJOR is ${IDF_VERSION_MAJOR}")

if(IDF_VERSION_MAJOR GREATER_EQUAL 6)
    # v6
    message("78/esp_wifi_connect: idf_component_register for v6 used")

    idf_component_register(
        SRCS
            "wifi_manager.cc"
            "wifi_internet.cc"
            "wifi_configuration_ap.cc"
            "wifi_station.cc"
            "ssid_manager.cc"
            "dns_server.cc"
        INCLUDE_DIRS
            "include"
        REQUIRES "esp_timer" "esp_http_server" "esp_wifi" "nvs_flash" "esp_http_client"
    )
else()
    # v5
    message("78/esp_wifi_connect: idf_component_register for v5 used")

    idf_component_register(
        SRCS
            "wifi_manager.cc"
            "wifi_internet.cc"
            "wifi_configuration_ap.cc"
            "wifi_station.cc"
            "ssid_manager.cc"
            "dns_server.cc"
        INCLUDE_DIRS
            "include"
        REQUIRES "esp_timer" "esp_http_server" "esp_wifi" "nvs_flash" "json" "esp_http_client"
    )
endif()

# Passport OS serves its own setup page (main/apps/home/home_upload.cc) and
# always starts the AP with external_portal=true, so the upstream web portal and
# its two pages (about 90 KB of flash) are only built on request.
option(WIFI_CONNECT_BUILTIN_PORTAL "Build the upstream esp-wifi-connect web portal" OFF)
if(WIFI_CONNECT_BUILTIN_PORTAL)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE WIFI_CONNECT_BUILTIN_PORTAL=1)
    target_add_binary_data(${COMPONENT_LIB} "assets/wifi_configuration.html" TEXT)
    target_add_binary_data(${COMPONENT_LIB} "assets/wifi_configuration_done.html" TEXT)
endif()
