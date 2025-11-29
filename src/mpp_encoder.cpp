#include "mpp_encoder.h"
#include <iostream>
#include <cstring>
#include <rockchip/rk_mpi_cmd.h>
#include <rockchip/mpp_buffer.h>
#include <rockchip/mpp_meta.h>

MppEncoder::MppEncoder(int width, int height, int fps, int bitrate)
    : ctx_(nullptr), mpi_(nullptr), cfg_(nullptr),
      width_(width), height_(height), fps_(fps), bitrate_(bitrate),
      input_buffer_(nullptr), frame_(nullptr), packet_(nullptr),
      nv12_buffer_(nullptr), frame_count_(0), initialized_(false),
      sps_pps_data_(nullptr), sps_pps_size_(0) {
}

MppEncoder::~MppEncoder() {
    deinit();
}

bool MppEncoder::init() {
    if (initialized_) {
        return true;
    }

    MPP_RET ret = MPP_OK;

    // 创建MPP上下文
    ret = mpp_create(&ctx_, &mpi_);
    if (ret != MPP_OK) {
        std::cerr << "mpp_create failed, ret: " << ret << std::endl;
        return false;
    }

    // 初始化为编码器，H.264格式
    ret = mpp_init(ctx_, MPP_CTX_ENC, MPP_VIDEO_CodingAVC);
    if (ret != MPP_OK) {
        std::cerr << "mpp_init failed, ret: " << ret << std::endl;
        mpp_destroy(ctx_);
        ctx_ = nullptr;
        return false;
    }

    // 配置编码器
    if (!setupEncoder()) {
        std::cerr << "setupEncoder failed" << std::endl;
        deinit();
        return false;
    }

    // 分配NV12转换缓冲区
    size_t nv12_size = width_ * height_ * 3 / 2;
    nv12_buffer_ = new uint8_t[nv12_size];

    // 获取SPS/PPS
    MppPacket header_packet = nullptr;
    ret = mpi_->control(ctx_, MPP_ENC_GET_EXTRA_INFO, &header_packet);
    if (ret == MPP_OK && header_packet) {
        void* header_data = mpp_packet_get_data(header_packet);
        size_t header_len = mpp_packet_get_length(header_packet);

        if (header_data && header_len > 0) {
            sps_pps_data_ = new uint8_t[header_len];
            memcpy(sps_pps_data_, header_data, header_len);
            sps_pps_size_ = header_len;

            std::cout << "Got SPS/PPS: " << sps_pps_size_ << " bytes" << std::endl;

            // 调试：显示SPS/PPS中的NAL单元类型
            for (size_t i = 0; i < sps_pps_size_; ) {
                // 查找起始码
                if (i + 4 <= sps_pps_size_ &&
                    sps_pps_data_[i] == 0 && sps_pps_data_[i+1] == 0 &&
                    sps_pps_data_[i+2] == 0 && sps_pps_data_[i+3] == 1) {
                    if (i + 5 <= sps_pps_size_) {
                        uint8_t nal_type = sps_pps_data_[i+4] & 0x1F;
                        std::cout << "  NAL type: " << (int)nal_type;
                        if (nal_type == 7) std::cout << " (SPS)";
                        else if (nal_type == 8) std::cout << " (PPS)";
                        std::cout << std::endl;
                    }
                    i += 4;
                } else {
                    i++;
                }
            }
        }
        mpp_packet_deinit(&header_packet);
    } else {
        std::cout << "Warning: Failed to get SPS/PPS, ret: " << ret << std::endl;
    }

    initialized_ = true;
    std::cout << "MPP encoder initialized: " << width_ << "x" << height_
              << " @ " << fps_ << " fps, bitrate: " << bitrate_ << std::endl;

    return true;
}

bool MppEncoder::setupEncoder() {
    MPP_RET ret = MPP_OK;

    // 创建编码器配置
    ret = mpp_enc_cfg_init(&cfg_);
    if (ret != MPP_OK) {
        std::cerr << "mpp_enc_cfg_init failed" << std::endl;
        return false;
    }

    // 从上下文获取当前配置
    ret = mpi_->control(ctx_, MPP_ENC_GET_CFG, cfg_);
    if (ret != MPP_OK) {
        std::cerr << "MPP_ENC_GET_CFG failed" << std::endl;
        return false;
    }

    // 设置编码参数
    // 准备参数
    mpp_enc_cfg_set_s32(cfg_, "prep:width", width_);
    mpp_enc_cfg_set_s32(cfg_, "prep:height", height_);
    mpp_enc_cfg_set_s32(cfg_, "prep:hor_stride", width_);
    mpp_enc_cfg_set_s32(cfg_, "prep:ver_stride", height_);
    mpp_enc_cfg_set_s32(cfg_, "prep:format", MPP_FMT_YUV420SP);  // NV12

    // RC参数
    mpp_enc_cfg_set_s32(cfg_, "rc:mode", MPP_ENC_RC_MODE_CBR);  // 恒定比特率
    mpp_enc_cfg_set_s32(cfg_, "rc:bps_target", bitrate_);
    mpp_enc_cfg_set_s32(cfg_, "rc:bps_max", bitrate_ * 5 / 4);
    mpp_enc_cfg_set_s32(cfg_, "rc:bps_min", bitrate_ * 3 / 4);
    mpp_enc_cfg_set_s32(cfg_, "rc:fps_in_num", fps_);
    mpp_enc_cfg_set_s32(cfg_, "rc:fps_in_denorm", 1);
    mpp_enc_cfg_set_s32(cfg_, "rc:fps_out_num", fps_);
    mpp_enc_cfg_set_s32(cfg_, "rc:fps_out_denorm", 1);
    mpp_enc_cfg_set_s32(cfg_, "rc:gop", fps_ / 2);  // GOP大小为0.5秒（低延迟）

    // Codec参数
    mpp_enc_cfg_set_s32(cfg_, "codec:type", MPP_VIDEO_CodingAVC);

    // H.264 profile
    mpp_enc_cfg_set_s32(cfg_, "h264:profile", 66);  // Baseline profile
    mpp_enc_cfg_set_s32(cfg_, "h264:level", 41);    // Level 4.1
    mpp_enc_cfg_set_s32(cfg_, "h264:cabac_en", 0);
    mpp_enc_cfg_set_s32(cfg_, "h264:cabac_idc", 0);
    mpp_enc_cfg_set_s32(cfg_, "h264:trans8x8", 0);

    // 应用配置
    ret = mpi_->control(ctx_, MPP_ENC_SET_CFG, cfg_);
    if (ret != MPP_OK) {
        std::cerr << "MPP_ENC_SET_CFG failed" << std::endl;
        return false;
    }

    // 设置SEI模式
    MppEncSeiMode sei_mode = MPP_ENC_SEI_MODE_ONE_FRAME;
    ret = mpi_->control(ctx_, MPP_ENC_SET_SEI_CFG, &sei_mode);
    if (ret != MPP_OK) {
        std::cerr << "MPP_ENC_SET_SEI_CFG failed" << std::endl;
    }

    return true;
}

void MppEncoder::deinit() {
    if (!initialized_) {
        return;
    }

    if (frame_) {
        mpp_frame_deinit(&frame_);
        frame_ = nullptr;
    }

    if (packet_) {
        mpp_packet_deinit(&packet_);
        packet_ = nullptr;
    }

    if (input_buffer_) {
        mpp_buffer_put(input_buffer_);
        input_buffer_ = nullptr;
    }

    if (cfg_) {
        mpp_enc_cfg_deinit(cfg_);
        cfg_ = nullptr;
    }

    if (ctx_) {
        mpi_->reset(ctx_);
        mpp_destroy(ctx_);
        ctx_ = nullptr;
        mpi_ = nullptr;
    }

    if (nv12_buffer_) {
        delete[] nv12_buffer_;
        nv12_buffer_ = nullptr;
    }

    if (sps_pps_data_) {
        delete[] sps_pps_data_;
        sps_pps_data_ = nullptr;
        sps_pps_size_ = 0;
    }

    initialized_ = false;
    std::cout << "MPP encoder deinitialized" << std::endl;
}

bool MppEncoder::convertYUYVToNV12(const uint8_t* yuyv, uint8_t* nv12) {
    // 红外相机：YUYV格式实际包含14位灰度数据
    // 每2个字节组成一个16位值（包含14位数据）
    // 需要先找到min/max，然后映射到8位灰度

    const uint16_t* raw16 = reinterpret_cast<const uint16_t*>(yuyv);
    int pixel_count = width_ * height_;

    // 第一步：找到min和max值（14位数据，范围0-16383）
    uint16_t min_val = 16383;
    uint16_t max_val = 0;

    for (int i = 0; i < pixel_count; i++) {
        uint16_t val = raw16[i] & 0x3FFF;  // 取低14位
        if (val < min_val) min_val = val;
        if (val > max_val) max_val = val;
    }

    // 第二步：映射到8位灰度
    uint8_t* y_plane = nv12;
    uint8_t* uv_plane = nv12 + pixel_count;

    float scale = (max_val > min_val) ? (255.0f / (max_val - min_val)) : 0.0f;

    for (int i = 0; i < pixel_count; i++) {
        uint16_t val = raw16[i] & 0x3FFF;  // 取低14位

        // Min/Max归一化到0-255
        uint8_t gray;
        if (max_val > min_val) {
            gray = static_cast<uint8_t>((val - min_val) * scale);
        } else {
            gray = 128;  // 如果所有值相同，设为中间值
        }

        y_plane[i] = gray;
    }

    // 第三步：UV平面设为128（灰度图）
    // NV12格式的UV是4:2:0，即宽度和高度都减半
    int uv_size = (width_ / 2) * (height_ / 2) * 2;
    for (int i = 0; i < uv_size; i++) {
        uv_plane[i] = 128;  // 中性值，产生灰度图像
    }

    // 输出调试信息（每100帧输出一次）
    static int debug_count = 0;
    if (debug_count % 100 == 0) {
        std::cout << "14bit->8bit mapping: min=" << min_val
                  << ", max=" << max_val
                  << ", range=" << (max_val - min_val) << std::endl;
    }
    debug_count++;

    return true;
}

bool MppEncoder::encode(const uint8_t* input, size_t input_size,
                        uint8_t* output, size_t& output_size, bool& is_keyframe) {
    if (!initialized_) {
        std::cerr << "Encoder not initialized" << std::endl;
        return false;
    }

    MPP_RET ret = MPP_OK;

    // 转换YUYV到NV12
    if (!convertYUYVToNV12(input, nv12_buffer_)) {
        std::cerr << "Failed to convert YUYV to NV12" << std::endl;
        return false;
    }

    // 创建输入frame
    if (!frame_) {
        mpp_frame_init(&frame_);
    }

    mpp_frame_set_width(frame_, width_);
    mpp_frame_set_height(frame_, height_);
    mpp_frame_set_hor_stride(frame_, width_);
    mpp_frame_set_ver_stride(frame_, height_);
    mpp_frame_set_fmt(frame_, MPP_FMT_YUV420SP);

    // 分配或重用buffer
    size_t frame_size = width_ * height_ * 3 / 2;
    if (!input_buffer_) {
        ret = mpp_buffer_get(nullptr, &input_buffer_, frame_size);
        if (ret != MPP_OK) {
            std::cerr << "Failed to get buffer" << std::endl;
            return false;
        }
    }

    // 复制数据到MPP buffer
    void* buf_ptr = mpp_buffer_get_ptr(input_buffer_);
    memcpy(buf_ptr, nv12_buffer_, frame_size);

    mpp_frame_set_buffer(frame_, input_buffer_);

    // 设置EOS标志（我们不使用，持续编码）
    mpp_frame_set_eos(frame_, 0);

    // 发送frame到编码器
    ret = mpi_->encode_put_frame(ctx_, frame_);
    if (ret != MPP_OK) {
        std::cerr << "encode_put_frame failed, ret: " << ret << std::endl;
        return false;
    }

    // 获取编码后的packet
    ret = mpi_->encode_get_packet(ctx_, &packet_);
    if (ret != MPP_OK) {
        std::cerr << "encode_get_packet failed, ret: " << ret << std::endl;
        return false;
    }

    if (packet_) {
        void* pkt_data = mpp_packet_get_data(packet_);
        size_t pkt_len = mpp_packet_get_length(packet_);

        if (pkt_data && pkt_len > 0) {
            memcpy(output, pkt_data, pkt_len);
            output_size = pkt_len;

            // 检查是否是关键帧（通过meta数据）
            MppMeta meta = mpp_packet_get_meta(packet_);
            RK_S32 is_intra = 0;
            if (meta) {
                mpp_meta_get_s32(meta, KEY_OUTPUT_INTRA, &is_intra);
            }
            is_keyframe = (is_intra != 0);

            // 释放packet
            mpp_packet_deinit(&packet_);
            packet_ = nullptr;

            frame_count_++;
            return true;
        } else {
            mpp_packet_deinit(&packet_);
            packet_ = nullptr;
        }
    }

    return false;
}
