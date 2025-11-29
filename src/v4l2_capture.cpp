#include "v4l2_capture.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <cstring>
#include <iostream>
#include <errno.h>

V4L2Capture::V4L2Capture(const std::string& device, int width, int height)
    : device_name_(device), fd_(-1), width_(width), height_(height),
      pixel_format_(V4L2_PIX_FMT_YUYV), is_running_(false) {
}

V4L2Capture::~V4L2Capture() {
    stop();
    closeDevice();
}

bool V4L2Capture::init() {
    if (!openDevice()) {
        std::cerr << "Failed to open device" << std::endl;
        return false;
    }

    if (!initDevice()) {
        std::cerr << "Failed to init device" << std::endl;
        closeDevice();
        return false;
    }

    if (!initMmap()) {
        std::cerr << "Failed to init mmap" << std::endl;
        closeDevice();
        return false;
    }

    return true;
}

bool V4L2Capture::openDevice() {
    fd_ = open(device_name_.c_str(), O_RDWR | O_NONBLOCK, 0);
    if (fd_ < 0) {
        std::cerr << "Cannot open device: " << device_name_
                  << ", errno: " << errno << std::endl;
        return false;
    }

    // 检查是否是视频捕获设备
    struct v4l2_capability cap;
    if (ioctl(fd_, VIDIOC_QUERYCAP, &cap) < 0) {
        std::cerr << "VIDIOC_QUERYCAP failed" << std::endl;
        return false;
    }

    if (!(cap.capabilities & V4L2_CAP_VIDEO_CAPTURE)) {
        std::cerr << "Not a video capture device" << std::endl;
        return false;
    }

    if (!(cap.capabilities & V4L2_CAP_STREAMING)) {
        std::cerr << "Does not support streaming" << std::endl;
        return false;
    }

    return true;
}

bool V4L2Capture::initDevice() {
    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof(fmt));

    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = width_;
    fmt.fmt.pix.height = height_;
    fmt.fmt.pix.pixelformat = pixel_format_;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;

    if (ioctl(fd_, VIDIOC_S_FMT, &fmt) < 0) {
        std::cerr << "VIDIOC_S_FMT failed" << std::endl;
        return false;
    }

    // 验证设置
    if (fmt.fmt.pix.width != (uint32_t)width_ ||
        fmt.fmt.pix.height != (uint32_t)height_) {
        std::cerr << "Resolution not supported, got: "
                  << fmt.fmt.pix.width << "x" << fmt.fmt.pix.height << std::endl;
        width_ = fmt.fmt.pix.width;
        height_ = fmt.fmt.pix.height;
    }

    pixel_format_ = fmt.fmt.pix.pixelformat;
    std::cout << "V4L2: Format set to " << width_ << "x" << height_
              << ", pixelformat: " << std::hex << pixel_format_ << std::dec << std::endl;

    return true;
}

bool V4L2Capture::initMmap() {
    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof(req));

    req.count = 2;  // 减少缓冲区以降低延迟
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;

    if (ioctl(fd_, VIDIOC_REQBUFS, &req) < 0) {
        std::cerr << "VIDIOC_REQBUFS failed" << std::endl;
        return false;
    }

    if (req.count < 2) {
        std::cerr << "Insufficient buffer memory" << std::endl;
        return false;
    }

    buffers_.resize(req.count);

    for (size_t i = 0; i < req.count; i++) {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));

        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;

        if (ioctl(fd_, VIDIOC_QUERYBUF, &buf) < 0) {
            std::cerr << "VIDIOC_QUERYBUF failed" << std::endl;
            return false;
        }

        buffers_[i].length = buf.length;
        buffers_[i].start = mmap(NULL, buf.length,
                                 PROT_READ | PROT_WRITE,
                                 MAP_SHARED,
                                 fd_, buf.m.offset);

        if (buffers_[i].start == MAP_FAILED) {
            std::cerr << "mmap failed" << std::endl;
            return false;
        }
    }

    return true;
}

bool V4L2Capture::start() {
    if (is_running_) {
        return true;
    }

    if (!startCapture()) {
        return false;
    }

    is_running_ = true;
    return true;
}

bool V4L2Capture::startCapture() {
    // 将所有缓冲区入队
    for (size_t i = 0; i < buffers_.size(); i++) {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));

        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;

        if (ioctl(fd_, VIDIOC_QBUF, &buf) < 0) {
            std::cerr << "VIDIOC_QBUF failed" << std::endl;
            return false;
        }
    }

    // 开始捕获
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd_, VIDIOC_STREAMON, &type) < 0) {
        std::cerr << "VIDIOC_STREAMON failed" << std::endl;
        return false;
    }

    std::cout << "V4L2 capture started" << std::endl;
    return true;
}

void V4L2Capture::stop() {
    if (!is_running_) {
        return;
    }

    stopCapture();
    is_running_ = false;
}

void V4L2Capture::stopCapture() {
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd_, VIDIOC_STREAMOFF, &type) < 0) {
        std::cerr << "VIDIOC_STREAMOFF failed" << std::endl;
    }
    std::cout << "V4L2 capture stopped" << std::endl;
}

void V4L2Capture::closeDevice() {
    // 释放mmap缓冲区
    for (auto& buf : buffers_) {
        if (buf.start != nullptr && buf.start != MAP_FAILED) {
            munmap(buf.start, buf.length);
        }
    }
    buffers_.clear();

    if (fd_ >= 0) {
        close(fd_);
        fd_ = -1;
    }
}

uint8_t* V4L2Capture::getFrame(size_t& size) {
    if (!is_running_) {
        return nullptr;
    }

    struct v4l2_buffer buf;
    memset(&buf, 0, sizeof(buf));

    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;

    // 从队列中取出一个缓冲区
    if (ioctl(fd_, VIDIOC_DQBUF, &buf) < 0) {
        if (errno == EAGAIN) {
            return nullptr;  // 没有数据可用
        }
        std::cerr << "VIDIOC_DQBUF failed, errno: " << errno << std::endl;
        return nullptr;
    }

    size = buf.bytesused;
    uint8_t* frame_data = static_cast<uint8_t*>(buffers_[buf.index].start);

    // 重新入队
    if (ioctl(fd_, VIDIOC_QBUF, &buf) < 0) {
        std::cerr << "VIDIOC_QBUF failed" << std::endl;
        return nullptr;
    }

    return frame_data;
}
