#include "gx_capture.h"
#include "DxImageProc.h"
#include <iostream>
#include <cstring>
#include <unistd.h>

GxCapture::GxCapture(int width, int height)
    : width_(width), height_(height), device_handle_(nullptr),
      initialized_(false), running_(false), current_frame_(nullptr),
      frame_ready_(false), thread_id_(0), payload_size_(0) {
}

GxCapture::~GxCapture() {
    stop();
    if (current_frame_) {
        delete[] current_frame_;
        current_frame_ = nullptr;
    }
}

bool GxCapture::init() {
    if (initialized_) {
        return true;
    }

    GX_STATUS status = GX_STATUS_SUCCESS;

    // 初始化SDK库
    status = GXInitLib();
    if (status != GX_STATUS_SUCCESS) {
        std::cerr << "Failed to initialize GxIAPI library, status: " << status << std::endl;
        return false;
    }

    // 枚举设备
    uint32_t device_num = 0;
    status = GXUpdateAllDeviceList(&device_num, 1000);
    if (status != GX_STATUS_SUCCESS || device_num == 0) {
        std::cerr << "No Daheng camera found" << std::endl;
        GXCloseLib();
        return false;
    }

    std::cout << "Found " << device_num << " Daheng camera(s)" << std::endl;

    // 打开第一个设备
    if (!openDevice()) {
        GXCloseLib();
        return false;
    }

    // 配置设备
    if (!setupDevice()) {
        GXCloseDevice(device_handle_);
        device_handle_ = nullptr;
        GXCloseLib();
        return false;
    }

    initialized_ = true;
    std::cout << "Daheng camera initialized successfully" << std::endl;

    return true;
}

bool GxCapture::openDevice() {
    GX_STATUS status = GXOpenDeviceByIndex(1, &device_handle_);
    if (status != GX_STATUS_SUCCESS) {
        std::cerr << "Failed to open camera, status: " << status << std::endl;
        return false;
    }

    // 获取设备信息
    GX_STRING_VALUE vendor_name, model_name, serial_number;

    status = GXGetStringValue(device_handle_, "DeviceVendorName", &vendor_name);
    if (status == GX_STATUS_SUCCESS) {
        std::cout << "Vendor: " << vendor_name.strCurValue << std::endl;
    }

    status = GXGetStringValue(device_handle_, "DeviceModelName", &model_name);
    if (status == GX_STATUS_SUCCESS) {
        std::cout << "Model: " << model_name.strCurValue << std::endl;
    }

    status = GXGetStringValue(device_handle_, "DeviceSerialNumber", &serial_number);
    if (status == GX_STATUS_SUCCESS) {
        std::cout << "Serial: " << serial_number.strCurValue << std::endl;
    }

    return true;
}

bool GxCapture::setupDevice() {
    GX_STATUS status = GX_STATUS_SUCCESS;

    // 检查是否是彩色相机
    GX_NODE_ACCESS_MODE access_mode;
    status = GXGetNodeAccessMode(device_handle_, "PixelColorFilter", &access_mode);
    bool is_color = ((access_mode == GX_NODE_ACCESS_MODE_WO) ||
                     (access_mode == GX_NODE_ACCESS_MODE_RO) ||
                     (access_mode == GX_NODE_ACCESS_MODE_RW));

    if (is_color) {
        std::cerr << "This app only supports mono cameras!" << std::endl;
        return false;
    }

    // 获取数据流句柄
    uint32_t stream_num = 0;
    status = GXGetDataStreamNumFromDev(device_handle_, &stream_num);
    if (status != GX_STATUS_SUCCESS || stream_num < 1) {
        std::cerr << "Failed to get data stream" << std::endl;
        return false;
    }

    GX_DS_HANDLE stream_handle = nullptr;
    status = GXGetDataStreamHandleFromDev(device_handle_, 1, &stream_handle);
    if (status != GX_STATUS_SUCCESS || stream_handle == nullptr) {
        std::cerr << "Failed to get data stream handle" << std::endl;
        return false;
    }

    // 获取Payload大小
    status = GXGetPayLoadSize(stream_handle, &payload_size_);
    if (status != GX_STATUS_SUCCESS) {
        std::cerr << "Failed to get payload size" << std::endl;
        return false;
    }

    std::cout << "Payload size: " << payload_size_ << " bytes" << std::endl;

    // 分配帧缓冲
    current_frame_ = new uint8_t[payload_size_];

    // 设置包大小（优化网络传输）
    status = GXGetNodeAccessMode(device_handle_, "GevSCPSPacketSize", &access_mode);
    if (access_mode == GX_NODE_ACCESS_MODE_RW) {
        uint32_t packet_size = 0;
        status = GXGetOptimalPacketSize(device_handle_, &packet_size);
        if (status == GX_STATUS_SUCCESS) {
            GXSetIntValue(device_handle_, "GevSCPSPacketSize", packet_size);
            std::cout << "Packet size set to: " << packet_size << std::endl;
        }
    }

    // 设置包延迟为最小值（降低延迟）
    status = GXGetNodeAccessMode(device_handle_, "GevSCPD", &access_mode);
    if (access_mode == GX_NODE_ACCESS_MODE_RW) {
        GX_INT_VALUE value;
        status = GXGetIntValue(device_handle_, "GevSCPD", &value);
        if (status == GX_STATUS_SUCCESS) {
            GXSetIntValue(device_handle_, "GevSCPD", value.nMin);
        }
    }

    // 设置连续采集模式
    status = GXSetEnumValueByString(device_handle_, "AcquisitionMode", "Continuous");
    if (status != GX_STATUS_SUCCESS) {
        std::cerr << "Failed to set acquisition mode" << std::endl;
        return false;
    }

    // 关闭触发模式
    status = GXSetEnumValueByString(device_handle_, "TriggerMode", "Off");
    if (status != GX_STATUS_SUCCESS) {
        std::cerr << "Failed to set trigger mode" << std::endl;
        return false;
    }

    // 设置缓冲区数量（低延迟：2个缓冲区）
    uint64_t buffer_num = 2;
    status = GXSetAcqusitionBufferNumber(device_handle_, buffer_num);
    if (status != GX_STATUS_SUCCESS) {
        std::cerr << "Warning: Failed to set buffer number" << std::endl;
    }

    // 设置传输块大小
    status = GXGetNodeAccessMode(stream_handle, "StreamTransferSize", &access_mode);
    if ((access_mode == GX_NODE_ACCESS_MODE_RO) ||
        (access_mode == GX_NODE_ACCESS_MODE_WO) ||
        (access_mode == GX_NODE_ACCESS_MODE_RW)) {
        status = GXSetIntValue(stream_handle, "StreamTransferSize", 64 * 1024);
    }

    // 设置传输块数量
    status = GXGetNodeAccessMode(stream_handle, "StreamTransferNumberUrb", &access_mode);
    if ((access_mode == GX_NODE_ACCESS_MODE_RO) ||
        (access_mode == GX_NODE_ACCESS_MODE_WO) ||
        (access_mode == GX_NODE_ACCESS_MODE_RW)) {
        status = GXSetIntValue(stream_handle, "StreamTransferNumberUrb", 64);
    }

    return true;
}

bool GxCapture::start() {
    if (!initialized_ || running_) {
        return false;
    }

    // 开始采集
    GX_STATUS status = GXStreamOn(device_handle_);
    if (status != GX_STATUS_SUCCESS) {
        std::cerr << "Failed to start acquisition, status: " << status << std::endl;
        return false;
    }

    // 启动采集线程
    running_ = true;
    int ret = pthread_create(&thread_id_, nullptr, acquisitionThread, this);
    if (ret != 0) {
        std::cerr << "Failed to create acquisition thread" << std::endl;
        GXStreamOff(device_handle_);
        running_ = false;
        return false;
    }

    std::cout << "Daheng camera started successfully" << std::endl;
    return true;
}

void GxCapture::stop() {
    if (!running_) {
        return;
    }

    running_ = false;

    // 等待线程结束
    if (thread_id_ != 0) {
        pthread_join(thread_id_, nullptr);
        thread_id_ = 0;
    }

    // 停止采集
    if (device_handle_) {
        GXStreamOff(device_handle_);
        GXCloseDevice(device_handle_);
        device_handle_ = nullptr;
    }

    if (initialized_) {
        GXCloseLib();
        initialized_ = false;
    }

    std::cout << "Daheng camera stopped" << std::endl;
}

void* GxCapture::acquisitionThread(void* param) {
    GxCapture* capture = static_cast<GxCapture*>(param);
    capture->processFrames();
    return nullptr;
}

void GxCapture::processFrames() {
    PGX_FRAME_BUFFER frame_buffer = nullptr;
    uint32_t frame_count = 0;

    std::cout << "Acquisition thread started" << std::endl;

    while (running_) {
        // 获取一帧
        GX_STATUS status = GXDQBuf(device_handle_, &frame_buffer, 1000);

        if (status == GX_STATUS_TIMEOUT) {
            continue;
        }

        if (status != GX_STATUS_SUCCESS) {
            std::cerr << "Failed to get frame, status: " << status << std::endl;
            break;
        }

        if (frame_buffer->nStatus != GX_FRAME_STATUS_SUCCESS) {
            std::cerr << "Abnormal frame status: " << frame_buffer->nStatus << std::endl;
            GXQBuf(device_handle_, frame_buffer);
            continue;
        }

        // 处理帧数据
        {
            std::lock_guard<std::mutex> lock(frame_mutex_);

            // 转换像素格式
            switch (frame_buffer->nPixelFormat) {
                case GX_PIXEL_FORMAT_MONO8:
                    // 直接复制
                    memcpy(current_frame_, frame_buffer->pImgBuf, payload_size_);
                    break;

                case GX_PIXEL_FORMAT_MONO10:
                case GX_PIXEL_FORMAT_MONO12:
                    // 10/12位转8位
                    DxRaw16toRaw8(
                        (unsigned char*)frame_buffer->pImgBuf,
                        current_frame_,
                        frame_buffer->nWidth,
                        frame_buffer->nHeight,
                        DX_BIT_2_9
                    );
                    break;

                default:
                    std::cerr << "Unsupported pixel format: " << frame_buffer->nPixelFormat << std::endl;
                    GXQBuf(device_handle_, frame_buffer);
                    continue;
            }

            frame_ready_ = true;
            frame_cv_.notify_one();
        }

        // 归还缓冲区
        status = GXQBuf(device_handle_, frame_buffer);
        if (status != GX_STATUS_SUCCESS) {
            std::cerr << "Failed to queue buffer" << std::endl;
            break;
        }

        frame_count++;
    }

    std::cout << "Acquisition thread exited, total frames: " << frame_count << std::endl;
}

uint8_t* GxCapture::getFrame(size_t& size) {
    if (!running_) {
        return nullptr;
    }

    std::unique_lock<std::mutex> lock(frame_mutex_);

    // 等待新帧（最多等待100ms）
    if (!frame_cv_.wait_for(lock, std::chrono::milliseconds(100),
                            [this] { return frame_ready_; })) {
        return nullptr;  // 超时
    }

    frame_ready_ = false;
    size = payload_size_;
    return current_frame_;
}
