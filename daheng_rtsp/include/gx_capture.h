#ifndef GX_CAPTURE_H
#define GX_CAPTURE_H

#include <string>
#include <cstdint>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include "GxIAPI.h"

class GxCapture {
public:
    GxCapture(int width, int height);
    ~GxCapture();

    bool init();
    bool start();
    void stop();

    // 获取一帧数据，返回nullptr表示失败
    // 返回的数据是8位灰度图像
    uint8_t* getFrame(size_t& size);

    int getWidth() const { return width_; }
    int getHeight() const { return height_; }

private:
    bool openDevice();
    bool setupDevice();
    static void* acquisitionThread(void* param);
    void processFrames();

    int width_;
    int height_;
    GX_DEV_HANDLE device_handle_;
    bool initialized_;
    std::atomic<bool> running_;

    // 帧缓冲
    uint8_t* current_frame_;
    std::mutex frame_mutex_;
    std::condition_variable frame_cv_;
    bool frame_ready_;

    pthread_t thread_id_;
    uint32_t payload_size_;
};

#endif // GX_CAPTURE_H
