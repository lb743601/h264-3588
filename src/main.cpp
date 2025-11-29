#include "v4l2_capture.h"
#include "mpp_encoder.h"
#include "rtsp_server.h"
#include <iostream>
#include <csignal>
#include <atomic>
#include <thread>
#include <chrono>
#include <unistd.h>

std::atomic<bool> g_running(true);

void signalHandler(int signum) {
    std::cout << "\nReceived signal " << signum << ", stopping..." << std::endl;
    g_running = false;
}

int main(int argc, char* argv[]) {
    // 设置信号处理
    signal(SIGINT, signalHandler);
    signal(SIGTERM, signalHandler);

    // 配置参数（优化低延迟）
    const char* device = "/dev/video0";
    const int width = 640;
    const int height = 512;
    const int fps = 50;  // 提高到50fps以降低延迟
    const int bitrate = 3000000;  // 3 Mbps（提高比特率以适应更高帧率）
    const int rtsp_port = 8555;
    const char* rtsp_stream_name = "usbcam";
    const char* server_ip = "192.168.6.6";

    std::cout << "========================================" << std::endl;
    std::cout << "RK3588 USB Camera RTSP Streaming Server" << std::endl;
    std::cout << "========================================" << std::endl;
    std::cout << "Camera: " << device << std::endl;
    std::cout << "Resolution: " << width << "x" << height << std::endl;
    std::cout << "FPS: " << fps << std::endl;
    std::cout << "Bitrate: " << bitrate / 1000 << " kbps" << std::endl;
    std::cout << "RTSP URL: rtsp://" << server_ip << ":" << rtsp_port
              << "/" << rtsp_stream_name << std::endl;
    std::cout << "========================================" << std::endl;

    // 初始化V4L2相机
    V4L2Capture camera(device, width, height);
    if (!camera.init()) {
        std::cerr << "Failed to initialize camera" << std::endl;
        return -1;
    }

    if (!camera.start()) {
        std::cerr << "Failed to start camera" << std::endl;
        return -1;
    }

    std::cout << "Camera started successfully" << std::endl;

    // 初始化MPP编码器
    MppEncoder encoder(width, height, fps, bitrate);
    if (!encoder.init()) {
        std::cerr << "Failed to initialize encoder" << std::endl;
        camera.stop();
        return -1;
    }

    std::cout << "Encoder initialized successfully" << std::endl;

    // 初始化RTSP服务器
    RtspServer rtsp_server(rtsp_port, rtsp_stream_name, server_ip);
    if (!rtsp_server.start()) {
        std::cerr << "Failed to start RTSP server" << std::endl;
        encoder.deinit();
        camera.stop();
        return -1;
    }

    std::cout << "RTSP server started successfully" << std::endl;
    std::cout << "\nStreaming... Press Ctrl+C to stop\n" << std::endl;

    // 分配编码输出缓冲区
    const size_t output_buffer_size = width * height;  // 足够大的缓冲区
    uint8_t* encoded_data = new uint8_t[output_buffer_size];

    // 帧计数和统计
    int frame_count = 0;
    int encoded_count = 0;
    auto start_time = std::chrono::steady_clock::now();
    auto last_stats_time = start_time;

    // 性能分析统计
    double total_capture_time = 0;
    double total_encode_time = 0;
    double total_send_time = 0;
    int perf_sample_count = 0;

    // 主循环
    while (g_running) {
        auto loop_start = std::chrono::high_resolution_clock::now();

        // 从相机获取一帧
        auto capture_start = std::chrono::high_resolution_clock::now();
        size_t frame_size = 0;
        uint8_t* frame_data = camera.getFrame(frame_size);
        auto capture_end = std::chrono::high_resolution_clock::now();

        if (frame_data && frame_size > 0) {
            frame_count++;

            // 编码帧
            auto encode_start = std::chrono::high_resolution_clock::now();
            size_t encoded_size = 0;
            bool is_keyframe = false;

            if (encoder.encode(frame_data, frame_size, encoded_data, encoded_size, is_keyframe)) {
                auto encode_end = std::chrono::high_resolution_clock::now();
                encoded_count++;

                // 如果是关键帧，先发送SPS/PPS
                auto send_start = std::chrono::high_resolution_clock::now();
                if (is_keyframe) {
                    size_t sps_pps_size = 0;
                    const uint8_t* sps_pps_data = encoder.getSPSPPS(sps_pps_size);
                    if (sps_pps_data && sps_pps_size > 0) {
                        rtsp_server.sendH264Frame(sps_pps_data, sps_pps_size, false);
                    }
                }

                // 发送编码帧到RTSP服务器
                rtsp_server.sendH264Frame(encoded_data, encoded_size, is_keyframe);
                auto send_end = std::chrono::high_resolution_clock::now();

                // 性能统计
                total_capture_time += std::chrono::duration<double, std::milli>(capture_end - capture_start).count();
                total_encode_time += std::chrono::duration<double, std::milli>(encode_end - encode_start).count();
                total_send_time += std::chrono::duration<double, std::milli>(send_end - send_start).count();
                perf_sample_count++;

                // 输出关键帧信息
                if (is_keyframe) {
                    std::cout << "[I-Frame] Encoded frame " << encoded_count
                              << ", size: " << encoded_size << " bytes" << std::endl;
                }
            }

            // 每5秒输出一次统计信息
            auto current_time = std::chrono::steady_clock::now();
            auto stats_duration = std::chrono::duration_cast<std::chrono::seconds>(
                current_time - last_stats_time).count();

            if (stats_duration >= 5) {
                auto total_duration = std::chrono::duration_cast<std::chrono::seconds>(
                    current_time - start_time).count();

                double actual_fps = total_duration > 0 ? (double)frame_count / total_duration : 0;
                double encode_fps = total_duration > 0 ? (double)encoded_count / total_duration : 0;

                std::cout << "\n--- Statistics ---" << std::endl;
                std::cout << "Running time: " << total_duration << "s" << std::endl;
                std::cout << "Total frames captured: " << frame_count << std::endl;
                std::cout << "Total frames encoded: " << encoded_count << std::endl;
                std::cout << "Capture FPS: " << actual_fps << std::endl;
                std::cout << "Encode FPS: " << encode_fps << std::endl;

                // 性能分析
                if (perf_sample_count > 0) {
                    double avg_capture = total_capture_time / perf_sample_count;
                    double avg_encode = total_encode_time / perf_sample_count;
                    double avg_send = total_send_time / perf_sample_count;
                    double avg_total = avg_capture + avg_encode + avg_send;

                    std::cout << "\n--- Performance Analysis (avg ms/frame) ---" << std::endl;
                    std::cout << "Capture: " << avg_capture << " ms" << std::endl;
                    std::cout << "Encode:  " << avg_encode << " ms" << std::endl;
                    std::cout << "Send:    " << avg_send << " ms" << std::endl;
                    std::cout << "Total:   " << avg_total << " ms" << std::endl;
                    std::cout << "Theoretical max FPS: " << (1000.0 / avg_total) << std::endl;

                    // 重置性能计数器
                    total_capture_time = 0;
                    total_encode_time = 0;
                    total_send_time = 0;
                    perf_sample_count = 0;
                }
                std::cout << "------------------\n" << std::endl;

                last_stats_time = current_time;
            }
        } else {
            // 没有数据，短暂休眠
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        // 不需要额外的sleep，让系统尽可能快地处理
        // std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    // 清理资源
    std::cout << "\nCleaning up..." << std::endl;

    delete[] encoded_data;
    rtsp_server.stop();
    encoder.deinit();
    camera.stop();

    std::cout << "Program exited successfully" << std::endl;

    return 0;
}
