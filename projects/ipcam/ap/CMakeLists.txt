armino_component_register(
    SRCS ap_main.c camera.c http_server.c settings.c config_values.c dvp_frame_list.c rtp_h264.c rtsp_server.c rtp_probe.c h264_low_delay.c rtp_send_budget.c
    INCLUDE_DIRS .
    PRIV_REQUIRES media_service multimedia bk_camera bk_wifi bk_netif lwip_intf_v2_1 easy_flash)
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=dvp_camera_i2c_write_uint8")
