#include "rtsp_server.h"
#include <iostream>
#include <sstream>
#include <cstring>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <algorithm>
#include <random>

RtspServer::RtspServer(int port, const std::string& stream_name, const std::string& bind_ip)
    : port_(port), stream_name_(stream_name), bind_ip_(bind_ip),
      server_fd_(-1), running_(false), rtp_seq_(0), rtp_timestamp_(0) {

    // 生成随机SSRC
    std::random_device rd;
    ssrc_ = rd();
}

RtspServer::~RtspServer() {
    stop();
}

std::string RtspServer::getRtspUrl() const {
    return "rtsp://" + bind_ip_ + ":" + std::to_string(port_) + "/" + stream_name_;
}

bool RtspServer::start() {
    if (running_) {
        return true;
    }

    // 创建服务器socket
    server_fd_ = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd_ < 0) {
        std::cerr << "Failed to create socket" << std::endl;
        return false;
    }

    // 设置socket选项
    int opt = 1;
    setsockopt(server_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    // 绑定地址
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_port = htons(port_);

    if (bind_ip_ == "0.0.0.0") {
        server_addr.sin_addr.s_addr = INADDR_ANY;
    } else {
        inet_pton(AF_INET, bind_ip_.c_str(), &server_addr.sin_addr);
    }

    if (bind(server_fd_, (struct sockaddr*)&server_addr, sizeof(server_addr)) < 0) {
        std::cerr << "Failed to bind socket on port " << port_ << std::endl;
        close(server_fd_);
        server_fd_ = -1;
        return false;
    }

    // 开始监听
    if (listen(server_fd_, 5) < 0) {
        std::cerr << "Failed to listen" << std::endl;
        close(server_fd_);
        server_fd_ = -1;
        return false;
    }

    running_ = true;
    accept_thread_ = std::thread(&RtspServer::acceptClients, this);

    std::cout << "RTSP server started on rtsp://" << bind_ip_ << ":" << port_
              << "/" << stream_name_ << std::endl;

    return true;
}

void RtspServer::stop() {
    if (!running_) {
        return;
    }

    running_ = false;

    // 关闭服务器socket
    if (server_fd_ >= 0) {
        close(server_fd_);
        server_fd_ = -1;
    }

    // 等待接受线程结束
    if (accept_thread_.joinable()) {
        accept_thread_.join();
    }

    // 关闭所有客户端连接
    std::lock_guard<std::mutex> lock(clients_mutex_);
    for (auto& client : clients_) {
        if (client.rtp_socket >= 0) {
            close(client.rtp_socket);
        }
        if (client.rtcp_socket >= 0) {
            close(client.rtcp_socket);
        }
    }
    clients_.clear();

    std::cout << "RTSP server stopped" << std::endl;
}

void RtspServer::acceptClients() {
    while (running_) {
        struct sockaddr_in client_addr;
        socklen_t addr_len = sizeof(client_addr);

        int client_fd = accept(server_fd_, (struct sockaddr*)&client_addr, &addr_len);
        if (client_fd < 0) {
            if (running_) {
                std::cerr << "Accept failed" << std::endl;
            }
            continue;
        }

        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, INET_ADDRSTRLEN);
        std::cout << "Client connected from " << client_ip << std::endl;

        // 在新线程中处理客户端
        std::thread([this, client_fd]() {
            handleClient(client_fd);
        }).detach();
    }
}

void RtspServer::handleClient(int client_fd) {
    char buffer[4096];
    ClientInfo client_info;
    client_info.rtp_socket = -1;
    client_info.rtcp_socket = -1;
    client_info.is_playing = false;

    while (running_) {
        memset(buffer, 0, sizeof(buffer));
        int n = recv(client_fd, buffer, sizeof(buffer) - 1, 0);

        if (n <= 0) {
            break;
        }

        std::string request(buffer, n);
        std::istringstream iss(request);
        std::string method, url, version;
        iss >> method >> url >> version;

        std::cout << "RTSP Request: " << method << " " << url << std::endl;

        // 提取CSeq
        std::string cseq;
        size_t pos = request.find("CSeq:");
        if (pos != std::string::npos) {
            size_t end = request.find("\r\n", pos);
            cseq = request.substr(pos + 6, end - pos - 6);
        }

        std::ostringstream response;

        if (method == "OPTIONS") {
            response << "RTSP/1.0 200 OK\r\n"
                    << "CSeq: " << cseq << "\r\n"
                    << "Public: OPTIONS, DESCRIBE, SETUP, PLAY, TEARDOWN\r\n"
                    << "\r\n";

        } else if (method == "DESCRIBE") {
            // 生成SDP
            std::ostringstream sdp;
            sdp << "v=0\r\n"
                << "o=- 0 0 IN IP4 " << bind_ip_ << "\r\n"
                << "s=H264 Stream\r\n"
                << "c=IN IP4 " << bind_ip_ << "\r\n"
                << "t=0 0\r\n"
                << "m=video 0 RTP/AVP 96\r\n"
                << "a=rtpmap:96 H264/90000\r\n"
                << "a=fmtp:96 packetization-mode=1\r\n"
                << "a=control:track0\r\n";

            std::string sdp_content = sdp.str();

            response << "RTSP/1.0 200 OK\r\n"
                    << "CSeq: " << cseq << "\r\n"
                    << "Content-Type: application/sdp\r\n"
                    << "Content-Length: " << sdp_content.length() << "\r\n"
                    << "\r\n"
                    << sdp_content;

        } else if (method == "SETUP") {
            // 提取客户端RTP/RTCP端口
            pos = request.find("client_port=");
            if (pos != std::string::npos) {
                size_t dash_pos = request.find("-", pos);
                size_t end_pos = request.find_first_of(";\r\n", dash_pos);

                std::string rtp_port_str = request.substr(pos + 12, dash_pos - pos - 12);
                std::string rtcp_port_str = request.substr(dash_pos + 1, end_pos - dash_pos - 1);

                client_info.client_rtp_port = std::stoi(rtp_port_str);
                client_info.client_rtcp_port = std::stoi(rtcp_port_str);

                // 提取客户端IP
                struct sockaddr_in addr;
                socklen_t addr_len = sizeof(addr);
                getpeername(client_fd, (struct sockaddr*)&addr, &addr_len);
                char ip[INET_ADDRSTRLEN];
                inet_ntop(AF_INET, &addr.sin_addr, ip, INET_ADDRSTRLEN);
                client_info.client_ip = ip;

                // 创建RTP/RTCP sockets
                client_info.rtp_socket = socket(AF_INET, SOCK_DGRAM, 0);
                client_info.rtcp_socket = socket(AF_INET, SOCK_DGRAM, 0);

                // 绑定服务器端口（使用任意可用端口）
                struct sockaddr_in rtp_addr;
                memset(&rtp_addr, 0, sizeof(rtp_addr));
                rtp_addr.sin_family = AF_INET;
                rtp_addr.sin_addr.s_addr = INADDR_ANY;
                rtp_addr.sin_port = 0;  // 自动分配

                bind(client_info.rtp_socket, (struct sockaddr*)&rtp_addr, sizeof(rtp_addr));

                socklen_t len = sizeof(rtp_addr);
                getsockname(client_info.rtp_socket, (struct sockaddr*)&rtp_addr, &len);
                client_info.server_rtp_port = ntohs(rtp_addr.sin_port);
                client_info.server_rtcp_port = client_info.server_rtp_port + 1;

                // 生成session ID
                client_info.session_id = "12345678";

                response << "RTSP/1.0 200 OK\r\n"
                        << "CSeq: " << cseq << "\r\n"
                        << "Transport: RTP/AVP;unicast;client_port="
                        << client_info.client_rtp_port << "-" << client_info.client_rtcp_port
                        << ";server_port=" << client_info.server_rtp_port << "-"
                        << client_info.server_rtcp_port << "\r\n"
                        << "Session: " << client_info.session_id << "\r\n"
                        << "\r\n";
            }

        } else if (method == "PLAY") {
            client_info.is_playing = true;

            // 添加到客户端列表
            {
                std::lock_guard<std::mutex> lock(clients_mutex_);
                clients_.push_back(client_info);
            }

            response << "RTSP/1.0 200 OK\r\n"
                    << "CSeq: " << cseq << "\r\n"
                    << "Session: " << client_info.session_id << "\r\n"
                    << "Range: npt=0.000-\r\n"
                    << "\r\n";

        } else if (method == "TEARDOWN") {
            client_info.is_playing = false;

            // 从客户端列表移除
            {
                std::lock_guard<std::mutex> lock(clients_mutex_);
                clients_.erase(
                    std::remove_if(clients_.begin(), clients_.end(),
                        [&](const ClientInfo& c) {
                            return c.session_id == client_info.session_id;
                        }),
                    clients_.end()
                );
            }

            response << "RTSP/1.0 200 OK\r\n"
                    << "CSeq: " << cseq << "\r\n"
                    << "\r\n";

            if (client_info.rtp_socket >= 0) {
                close(client_info.rtp_socket);
            }
            if (client_info.rtcp_socket >= 0) {
                close(client_info.rtcp_socket);
            }

            send(client_fd, response.str().c_str(), response.str().length(), 0);
            break;
        }

        // 发送响应
        std::string response_str = response.str();
        if (!response_str.empty()) {
            send(client_fd, response_str.c_str(), response_str.length(), 0);
        }
    }

    close(client_fd);
}

void RtspServer::sendH264Frame(const uint8_t* data, size_t size, bool is_keyframe) {
    if (!running_ || size == 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(rtp_mutex_);
    std::lock_guard<std::mutex> clients_lock(clients_mutex_);

    // 查找所有NAL单元
    std::vector<std::pair<size_t, size_t>> nal_units;  // start, size
    size_t pos = 0;

    while (pos < size) {
        // 查找起始码
        size_t start_code_size = 0;
        if (pos + 3 <= size && data[pos] == 0 && data[pos + 1] == 0) {
            if (data[pos + 2] == 1) {
                start_code_size = 3;
            } else if (pos + 4 <= size && data[pos + 2] == 0 && data[pos + 3] == 1) {
                start_code_size = 4;
            }
        }

        if (start_code_size > 0) {
            size_t nal_start = pos + start_code_size;
            size_t nal_end = nal_start;

            // 查找下一个起始码或数据结束
            while (nal_end < size) {
                if (nal_end + 3 <= size &&
                    data[nal_end] == 0 && data[nal_end + 1] == 0 &&
                    (data[nal_end + 2] == 1 ||
                     (nal_end + 4 <= size && data[nal_end + 2] == 0 && data[nal_end + 3] == 1))) {
                    break;
                }
                nal_end++;
            }

            if (nal_end > nal_start) {
                nal_units.push_back({nal_start, nal_end - nal_start});
            }
            pos = nal_end;
        } else {
            pos++;
        }
    }

    // 调试输出 - 显示所有NAL单元类型
    if (!nal_units.empty() && !clients_.empty()) {
        static int frame_count = 0;
        if (frame_count < 5 || (is_keyframe && frame_count < 200)) {  // 前5帧和前200帧的关键帧
            std::cout << "RTP Frame " << frame_count << " [" << (is_keyframe ? "KEY" : "P")
                      << "], total size: " << size << " bytes, NAL units: " << nal_units.size() << " - Types: ";
            for (size_t i = 0; i < nal_units.size() && i < 10; i++) {
                uint8_t nal_type = data[nal_units[i].first] & 0x1F;
                std::cout << (int)nal_type;
                if (nal_type == 7) std::cout << "(SPS)";
                else if (nal_type == 8) std::cout << "(PPS)";
                else if (nal_type == 5) std::cout << "(IDR)";
                else if (nal_type == 1) std::cout << "(P)";
                std::cout << " ";
            }
            std::cout << std::endl;
        }
        frame_count++;
    }

    // 对每个客户端发送NAL单元
    for (auto& client : clients_) {
        if (!client.is_playing) {
            continue;
        }

        // 准备目标地址
        struct sockaddr_in dest_addr;
        memset(&dest_addr, 0, sizeof(dest_addr));
        dest_addr.sin_family = AF_INET;
        inet_pton(AF_INET, client.client_ip.c_str(), &dest_addr.sin_addr);
        dest_addr.sin_port = htons(client.client_rtp_port);

        uint8_t rtp_packet[MTU_SIZE];

        // 发送每个NAL单元
        for (size_t i = 0; i < nal_units.size(); i++) {
            size_t nal_start = nal_units[i].first;
            size_t nal_size = nal_units[i].second;
            bool is_last_nal = (i == nal_units.size() - 1);

            // 如果NAL单元小于MTU，直接发送
            if (nal_size + 12 <= MTU_SIZE) {
                // 构建RTP header
                rtp_packet[0] = 0x80;  // V=2, P=0, X=0, CC=0
                rtp_packet[1] = 96;    // PT=96 (H264)
                if (is_last_nal) {
                    rtp_packet[1] |= 0x80;  // Marker bit
                }
                rtp_packet[2] = (rtp_seq_ >> 8) & 0xFF;
                rtp_packet[3] = rtp_seq_ & 0xFF;
                rtp_packet[4] = (rtp_timestamp_ >> 24) & 0xFF;
                rtp_packet[5] = (rtp_timestamp_ >> 16) & 0xFF;
                rtp_packet[6] = (rtp_timestamp_ >> 8) & 0xFF;
                rtp_packet[7] = rtp_timestamp_ & 0xFF;
                rtp_packet[8] = (ssrc_ >> 24) & 0xFF;
                rtp_packet[9] = (ssrc_ >> 16) & 0xFF;
                rtp_packet[10] = (ssrc_ >> 8) & 0xFF;
                rtp_packet[11] = ssrc_ & 0xFF;

                // NAL数据
                memcpy(rtp_packet + 12, data + nal_start, nal_size);

                sendto(client.rtp_socket, rtp_packet, 12 + nal_size, 0,
                      (struct sockaddr*)&dest_addr, sizeof(dest_addr));

                rtp_seq_++;
            } else {
                // FU-A分片
                uint8_t nal_type = data[nal_start] & 0x1F;
                uint8_t nal_nri = data[nal_start] & 0x60;

                size_t offset = 1;  // 跳过NAL header
                bool first = true;

                while (offset < nal_size) {
                    size_t chunk_size = std::min((size_t)(MTU_SIZE - 14), nal_size - offset);
                    bool last = (offset + chunk_size >= nal_size);

                    // 构建RTP header
                    rtp_packet[0] = 0x80;  // V=2, P=0, X=0, CC=0
                    rtp_packet[1] = 96;    // PT=96 (H264)
                    if (last && is_last_nal) {
                        rtp_packet[1] |= 0x80;  // Marker bit
                    }
                    rtp_packet[2] = (rtp_seq_ >> 8) & 0xFF;
                    rtp_packet[3] = rtp_seq_ & 0xFF;
                    rtp_packet[4] = (rtp_timestamp_ >> 24) & 0xFF;
                    rtp_packet[5] = (rtp_timestamp_ >> 16) & 0xFF;
                    rtp_packet[6] = (rtp_timestamp_ >> 8) & 0xFF;
                    rtp_packet[7] = rtp_timestamp_ & 0xFF;
                    rtp_packet[8] = (ssrc_ >> 24) & 0xFF;
                    rtp_packet[9] = (ssrc_ >> 16) & 0xFF;
                    rtp_packet[10] = (ssrc_ >> 8) & 0xFF;
                    rtp_packet[11] = ssrc_ & 0xFF;

                    // FU indicator
                    rtp_packet[12] = nal_nri | 28;  // FU-A type (28)

                    // FU header
                    rtp_packet[13] = nal_type;
                    if (first) rtp_packet[13] |= 0x80;  // Start bit
                    if (last) rtp_packet[13] |= 0x40;   // End bit

                    // FU payload
                    memcpy(rtp_packet + 14, data + nal_start + offset, chunk_size);

                    sendto(client.rtp_socket, rtp_packet, 14 + chunk_size, 0,
                          (struct sockaddr*)&dest_addr, sizeof(dest_addr));

                    rtp_seq_++;
                    offset += chunk_size;
                    first = false;
                }
            }
        }
    }

    // 更新时间戳 (25fps, 90kHz clock)
    rtp_timestamp_ += 3600;  // 90000 / 25 = 3600
}

void RtspServer::sendRtpPacket(const uint8_t* data, size_t size, bool is_keyframe) {
    // 这个函数的实际工作在sendH264Frame中完成
    // 这里保留是为了接口一致性
}
