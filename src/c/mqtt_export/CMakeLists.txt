# mqtt_export_service — MQTT-based video export service
#
# Dependencies: libmosquitto-dev (sudo apt install libmosquitto-dev)

find_library(MOSQUITTO_LIB mosquitto REQUIRED)

add_executable(mqtt_export_service
    mqtt_export_service.c
    mqtt_export_handler.c
    mqtt_telemetry_publisher.c
    telemetry_ipc_client.c
    drm_mqtt_publisher.c
    drm_scenario_engine.c
    ${CMAKE_SOURCE_DIR}/vendor/cJSON/cJSON.c
)

target_include_directories(mqtt_export_service PRIVATE
    ${CMAKE_SOURCE_DIR}/src/c/mqtt_export
    ${CMAKE_SOURCE_DIR}/src/c/drm
    ${CMAKE_SOURCE_DIR}/vendor/cJSON
)

find_package(ZLIB REQUIRED)

target_link_libraries(mqtt_export_service
    ${MOSQUITTO_LIB}
    ZLIB::ZLIB
    pthread
    m
)

# event_query — lightweight CLI tool for querying event recorder via daemon IPC
add_executable(event_query
    ${CMAKE_SOURCE_DIR}/src/c/tools/event_query.c
    telemetry_ipc_client.c
)

target_include_directories(event_query PRIVATE
    ${CMAKE_SOURCE_DIR}/src/c/mqtt_export
)

target_link_libraries(event_query
    pthread
    m
)

# incident_report — automated incident analysis + CSV report generator
add_executable(incident_report
    ${CMAKE_SOURCE_DIR}/src/c/tools/incident_report.c
    telemetry_ipc_client.c
)

target_include_directories(incident_report PRIVATE
    ${CMAKE_SOURCE_DIR}/src/c/mqtt_export
)

target_link_libraries(incident_report
    pthread
    m
)
