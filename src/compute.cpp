#include <zmq.h>

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::string find_all(const std::string& text, const std::string& pattern) {
    std::vector<size_t> positions;
    if (!pattern.empty() && pattern.size() <= text.size()) {
        for (size_t i = 0; i + pattern.size() <= text.size(); ++i) {
            if (text.compare(i, pattern.size(), pattern) == 0) {
                positions.push_back(i);
            }
        }
    }
    if (positions.empty()) return "-1";
    std::string out;
    for (size_t i = 0; i < positions.size(); ++i) {
        if (i != 0) out += ";";
        out += std::to_string(positions[i]);
    }
    return out;
}

}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::cerr << "Usage: compute id port\n";
        return 1;
    }
    int id = std::atoi(argv[1]);
    std::string endpoint = std::string("tcp://*:") + argv[2];

    void* ctx = zmq_ctx_new();
    void* sock = zmq_socket(ctx, ZMQ_REP);
    if (zmq_bind(sock, endpoint.c_str()) != 0) {
        std::cerr << "Node " << id << ": cannot bind " << endpoint << "\n";
        return 1;
    }
    std::cout << "Node " << id << " listening on " << endpoint << std::endl;

    for (;;) {
        char buf[1 << 20];
        int n = zmq_recv(sock, buf, sizeof(buf) - 1, 0);
        if (n == -1) continue;
        std::string msg(buf, n);

        std::string reply;
        bool stop = false;
        if (msg == "ping") {
            reply = "pong";
        } else if (msg == "exit") {
            reply = "ok";
            stop = true;
        } else if (msg.rfind("exec\n", 0) == 0) {
            size_t sep = msg.find('\n', 5);
            if (sep == std::string::npos) {
                reply = "-1";
            } else {
                std::string text = msg.substr(5, sep - 5);
                std::string pattern = msg.substr(sep + 1);
                reply = find_all(text, pattern);
            }
        } else {
            reply = "error";
        }
        zmq_send(sock, reply.data(), reply.size(), 0);
        if (stop) break;
    }

    zmq_close(sock);
    zmq_ctx_term(ctx);
    return 0;
}
