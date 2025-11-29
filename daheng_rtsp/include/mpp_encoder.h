#ifndef MPP_ENCODER_H
#define MPP_ENCODER_H

#include <cstdint>
#include <cstddef>
#include <rockchip/rk_mpi.h>
#include <rockchip/mpp_frame.h>
#include <rockchip/mpp_packet.h>

class MppEncoder {
public:
    MppEncoder(int width, int height, int fps = 25, int bitrate = 2000000);
    ~MppEncoder();

    bool init();
    void deinit();

    // 编码YUV数据，输出H264数据
    // input: YUV数据（YUYV 4:2:2格式）
    // input_size: 输入数据大小
    // output: 输出H264数据（由调用者分配足够大的缓冲区）
    // output_size: 输出数据实际大小
    // is_keyframe: 是否是关键帧
    bool encode(const uint8_t* input, size_t input_size,
                uint8_t* output, size_t& output_size, bool& is_keyframe);

    int getWidth() const { return width_; }
    int getHeight() const { return height_; }

    // 获取SPS/PPS数据
    const uint8_t* getSPSPPS(size_t& size) const {
        size = sps_pps_size_;
        return sps_pps_data_;
    }

private:
    bool setupEncoder();
    bool convertYUYVToNV12(const uint8_t* yuyv, uint8_t* nv12);

    MppCtx ctx_;
    MppApi* mpi_;
    MppEncCfg cfg_;

    int width_;
    int height_;
    int fps_;
    int bitrate_;

    MppBuffer input_buffer_;
    MppFrame frame_;
    MppPacket packet_;

    uint8_t* nv12_buffer_;  // 用于YUYV到NV12的转换
    size_t frame_count_;
    bool initialized_;

    // SPS/PPS数据
    uint8_t* sps_pps_data_;
    size_t sps_pps_size_;
};

#endif // MPP_ENCODER_H
