# RK3588 USB Camera RTSP Streaming Server

基于RK3588开发板的USB相机RTSP流媒体服务器，使用硬件H.264编码。

## 功能特点

- **V4L2相机采集**: 支持USB红外相机（640x512分辨率）
- **MPP硬件编码**: 使用RK3588的硬件编码器进行H.264编码
- **RTSP服务器**: 实现标准RTSP协议，支持多客户端连接
- **低延迟**: 硬件编码确保低延迟和高性能

## 系统要求

- RK3588开发板
- Ubuntu 24.04 (Rockchip)
- USB相机（已测试红外相机640x512 YUYV格式）
- Rockchip MPP库

## 项目结构

```
.
├── CMakeLists.txt          # CMake构建配置
├── include/                # 头文件
│   ├── v4l2_capture.h     # V4L2相机采集模块
│   ├── mpp_encoder.h      # MPP硬件编码模块
│   └── rtsp_server.h      # RTSP服务器模块
├── src/                    # 源文件
│   ├── v4l2_capture.cpp
│   ├── mpp_encoder.cpp
│   ├── rtsp_server.cpp
│   └── main.cpp           # 主程序
└── build/                  # 编译输出目录
```

## 编译

### 安装依赖

```bash
sudo apt update
sudo apt install -y cmake g++ pkg-config v4l-utils
sudo apt install -y librockchip-mpp-dev librockchip-mpp1
```

### 编译项目

```bash
cd /home/ubuntu/264
mkdir -p build
cd build
cmake ..
make -j$(nproc)
```

编译成功后，可执行文件位于 `build/rtsp_server`

## 使用方法

### 基本运行

```bash
# 确保有权限访问video设备
sudo usermod -a -G video $USER
# 需要重新登录生效，或者使用sudo运行

# 运行服务器
cd /home/ubuntu/264/build
./rtsp_server
```

### 配置参数

当前配置（在 `src/main.cpp` 中）：

- **设备路径**: `/dev/video0`
- **分辨率**: 640x512
- **帧率**: 25 fps
- **比特率**: 2 Mbps
- **RTSP端口**: 8555
- **流名称**: usbcam
- **服务器IP**: 192.168.6.6

### RTSP URL

```
rtsp://192.168.6.6:8555/usbcam
```

## 客户端连接

### 使用VLC播放器

```bash
vlc rtsp://192.168.6.6:8555/usbcam
```

### 使用ffplay

```bash
ffplay -rtsp_transport tcp rtsp://192.168.6.6:8555/usbcam
```

### 使用GStreamer

```bash
gst-launch-1.0 rtspsrc location=rtsp://192.168.6.6:8555/usbcam ! \
    decodebin ! autovideosink
```

## 运行说明

1. **启动服务器**：运行程序后会自动初始化相机、编码器和RTSP服务器
2. **客户端连接**：上位机（192.168.6.1）可以通过RTSP URL连接
3. **多客户端支持**：支持多个客户端同时连接和断开
4. **统计信息**：每5秒输出一次帧率和编码统计信息
5. **停止服务器**：按 Ctrl+C 优雅退出

## 性能优化建议

1. **调整编码参数**: 在 `src/main.cpp` 中修改fps和bitrate
2. **CPU亲和性**: 可以设置程序运行在特定CPU核心上
3. **缓冲区大小**: 调整V4L2缓冲区数量（默认4个）
4. **GOP大小**: 在 `mpp_encoder.cpp` 中调整GOP参数

## 故障排查

### 相机无法打开

```bash
# 检查相机设备
ls -la /dev/video*

# 查看相机信息
v4l2-ctl -d /dev/video0 --all

# 检查权限
groups  # 确保用户在video组中
```

### 编码器初始化失败

```bash
# 检查MPP库
pkg-config --cflags --libs rockchip_mpp

# 查看内核模块
lsmod | grep mpp
```

### RTSP连接失败

```bash
# 检查端口占用
netstat -tlnp | grep 8555

# 检查防火墙
sudo ufw status

# 测试网络连接
ping 192.168.6.1
```

### 权限问题

```bash
# 临时使用sudo运行
sudo ./rtsp_server

# 或者添加用户到video组
sudo usermod -a -G video $USER
# 然后重新登录
```

## 技术细节

### V4L2采集流程

1. 打开设备 `/dev/video0`
2. 设置视频格式（YUYV 4:2:2）
3. 分配mmap缓冲区
4. 开始流传输
5. 循环获取帧数据

### MPP编码流程

1. 初始化MPP上下文
2. 配置编码器参数（H.264 Baseline）
3. 转换YUYV到NV12格式
4. 送入MPP编码器
5. 获取H.264编码数据

### RTSP服务器实现

- **协议支持**: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN
- **传输模式**: RTP over UDP
- **视频格式**: H.264, payload type 96
- **打包方式**: FU-A分片（支持大于MTU的NAL单元）

## 许可证

本项目仅供学习和研究使用。

## 作者

Generated with Claude Code
