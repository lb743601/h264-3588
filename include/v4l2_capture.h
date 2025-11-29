#ifndef V4L2_CAPTURE_H
#define V4L2_CAPTURE_H

#include <string>
#include <vector>
#include <cstdint>
#include <linux/videodev2.h>

class V4L2Capture {
public:
    V4L2Capture(const std::string& device, int width, int height);
    ~V4L2Capture();

    bool init();
    bool start();
    void stop();

    // 获取一帧数据，返回nullptr表示失败
    uint8_t* getFrame(size_t& size);

    int getWidth() const { return width_; }
    int getHeight() const { return height_; }
    uint32_t getPixelFormat() const { return pixel_format_; }

private:
    bool openDevice();
    bool initDevice();
    bool initMmap();
    bool startCapture();
    void stopCapture();
    void closeDevice();

    struct Buffer {
        void* start;
        size_t length;
    };

    std::string device_name_;
    int fd_;
    int width_;
    int height_;
    uint32_t pixel_format_;
    std::vector<Buffer> buffers_;
    bool is_running_;
};

#endif // V4L2_CAPTURE_H
