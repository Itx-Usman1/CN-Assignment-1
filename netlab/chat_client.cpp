// chat_client.cpp - Assignment (Section 11): multi-user chat client (two threads)
#include <atomic>
#include <iostream>
#include <string>
#include <thread>
#include "net.hpp"

int main(int argc, char** argv) {
    const char* host = (argc > 1) ? argv[1] : "127.0.0.1";
    const char* port = (argc > 2) ? argv[2] : "6000";
    try {
        net::Runtime runtime;
        net::Socket s = net::tcp_connect(host, port);
        std::atomic<bool> running{true};

        std::thread reader([&]() {
            char buf[1024];
            while (running) {
                long long n = net::recv_some(s.get(), buf, sizeof buf);
                if (n <= 0) {
                    running = false;
                    break;
                }
                std::cout.write(buf, static_cast<std::streamsize>(n));
                std::cout.flush();
            }
        });

        std::string line;
        while (running && std::getline(std::cin, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            line += "\n";
            if (!net::send_all(s.get(), line.data(), line.size())) break;
            if (line == "/quit\n") break;
        }

        running = false;
        net::shutdown_send(s.get());
        s.reset();
        if (reader.joinable()) reader.join();
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
