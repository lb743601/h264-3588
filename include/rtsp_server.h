#ifndef RTSP_SERVER_H
#define RTSP_SERVER_H

#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <cstdint>

class RtspServer {
public:
    RtspServer(int port, const std::string& stream_name, const std::string& bind_ip = "0.0.0.0");
    ~RtspServer();

    bool start();
    void stop();

    // 发送H264帧数据
    // data: H264数据（包含NAL单元）
    // size: 数据大小
    // is_keyframe: 是否是关键帧
    void sendH264Frame(const uint8_t* data, size_t size, bool is_keyframe);

    bool isRunning() const { return running_; }
    std::string getRtspUrl() const;

private:
    void acceptClients();
    void handleClient(int client_fd);
    void sendRtpPacket(const uint8_t* data, size_t size, bool is_keyframe);

    struct ClientInfo {
        int rtp_socket;
        int rtcp_socket;
        std::string client_ip;
        uint16_t client_rtp_port;
        uint16_t client_rtcp_port;
        uint16_t server_rtp_port;
        uint16_t server_rtcp_port;
        std::string session_id;
        bool is_playing;
    };

    int port_;
    std::string stream_name_;
    std::string bind_ip_;
    int server_fd_;
    std::atomic<bool> running_;

    std::thread accept_thread_;
    std::vector<ClientInfo> clients_;
    std::mutex clients_mutex_;

    // RTP相关
    uint16_t rtp_seq_;
    uint32_t rtp_timestamp_;
    uint32_t ssrc_;
    std::mutex rtp_mutex_;

    static constexpr size_t MTU_SIZE = 1400;
};

#endif // RTSP_SERVER_H
