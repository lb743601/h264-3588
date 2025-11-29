#!/bin/bash

# RK3588 RTSP Server 启动脚本

echo "========================================"
echo "RK3588 USB Camera RTSP Streaming Server"
echo "========================================"
echo ""

# 检查是否在正确的目录
if [ ! -f "build/rtsp_server" ]; then
    echo "错误: 找不到可执行文件 build/rtsp_server"
    echo "请先编译项目: cd build && cmake .. && make"
    exit 1
fi

# 检查相机设备
if [ ! -e "/dev/video0" ]; then
    echo "警告: 找不到相机设备 /dev/video0"
    echo "请检查相机是否已连接"
    exit 1
fi

# 检查权限
if [ ! -r "/dev/video0" ] || [ ! -w "/dev/video0" ]; then
    echo "警告: 没有访问 /dev/video0 的权限"
    echo "尝试使用sudo运行..."
    exec sudo "$0" "$@"
fi

echo "相机设备: /dev/video0"
echo "RTSP URL: rtsp://192.168.6.6:8555/usbcam"
echo ""
echo "启动服务器..."
echo "----------------------------------------"
echo ""

# 运行服务器
cd build
exec ./rtsp_server
