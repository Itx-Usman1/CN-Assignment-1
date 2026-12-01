// chat_server.cpp - Assignment (Section 11): multi-user chat server using select()
#include <algorithm>
#include <cctype>
#include <iostream>
#include <string>
#include <vector>
#include "net.hpp"

constexpr size_t MAX_CLIENTS = 60;
constexpr size_t MAX_LINE = 1024;

struct Client {
    net::Socket sock;
    std::string name;
    std::string inbuf;
    bool close_me = false;
};

static bool valid_nick(const std::string& name) {
    if (name.empty() || name.size() > 16) return false;
    for (unsigned char c : name) {
        if (!std::isalnum(c) && c != '_') return false;
    }
    return true;
}

static bool nick_in_use(const std::vector<Client>& clients, const std::string& name, size_t self_idx) {
    for (size_t i = 0; i < clients.size(); ++i) {
        if (i != self_idx && !clients[i].close_me && clients[i].name == name)
            return true;
    }
    return false;
}

static void send_line(socket_t s, const std::string& line) {
    std::string msg = line + "\n";
    net::send_all(s, msg.data(), msg.size());
}

static void broadcast(const std::vector<Client>& clients, const std::string& line, int skip_idx = -1) {
    std::string msg = line + "\n";
    for (size_t i = 0; i < clients.size(); ++i) {
        if (static_cast<int>(i) == skip_idx || clients[i].close_me) continue;
        net::send_all(clients[i].sock.get(), msg.data(), msg.size());
    }
}

static void handle_line(std::vector<Client>& clients, size_t idx, const std::string& line) {
    Client& c = clients[idx];
    if (line.empty()) return;

    if (line[0] == '/') {
        if (line == "/quit") {
            c.close_me = true;
            return;
        }
        if (line == "/who") {
            std::string out = "Users:";
            for (const auto& other : clients) {
                if (!other.close_me) out += " " + other.name;
            }
            send_line(c.sock.get(), out);
            return;
        }
        if (line.rfind("/nick ", 0) == 0) {
            std::string new_name = line.substr(6);
            while (!new_name.empty() && new_name.back() == ' ') new_name.pop_back();
            if (!valid_nick(new_name)) {
                send_line(c.sock.get(), "Error: invalid name (use 1-16 letters, digits, or _)");
                return;
            }
            if (nick_in_use(clients, new_name, idx)) {
                send_line(c.sock.get(), "Error: that name is in use");
                return;
            }
            std::string old_name = c.name;
            c.name = new_name;
            broadcast(clients, old_name + " is now " + new_name);
            return;
        }
        send_line(c.sock.get(), "Error: unknown command");
        return;
    }

    broadcast(clients, c.name + ": " + line, static_cast<int>(idx));
}

int main(int argc, char** argv) {
    const char* port = (argc > 1) ? argv[1] : "6000";
    try {
        net::Runtime runtime;
        net::Socket listener = net::tcp_listen(port);
        std::cout << "Chat server on port " << port << std::endl;

        std::vector<Client> clients;
        int next_id = 1;

        for (;;) {
            fd_set read_set;
            FD_ZERO(&read_set);
            FD_SET(listener.get(), &read_set);
            socket_t max_fd = listener.get();

            for (const auto& c : clients) {
                socket_t s = c.sock.get();
                FD_SET(s, &read_set);
                if (s > max_fd) max_fd = s;
            }

            int ready = select(static_cast<int>(max_fd) + 1, &read_set, nullptr, nullptr, nullptr);
            if (ready < 0) {
                std::cerr << "select failed: " << net::error_text(net::last_error()) << "\n";
                break;
            }

            // Check for new incoming connection
            if (FD_ISSET(listener.get(), &read_set)) {
                sockaddr_storage peer{};
                sock_len peer_len = sizeof peer;
                net::Socket s(accept(listener.get(),
                                     reinterpret_cast<sockaddr*>(&peer), &peer_len));
                if (s.valid()) {
                    if (clients.size() >= MAX_CLIENTS) {
                        send_line(s.get(), "Error: server is full");
                    } else {
                        std::string name = "user" + std::to_string(next_id++);
                        while (nick_in_use(clients, name, clients.size())) {
                            name = "user" + std::to_string(next_id++);
                        }
                        Client nc;
                        nc.sock = std::move(s);
                        nc.name = name;
                        send_line(nc.sock.get(), "Welcome " + nc.name);
                        broadcast(clients, nc.name + " joined");
                        clients.push_back(std::move(nc));
                        std::cout << name << " joined ("
                                  << net::peer_name(reinterpret_cast<sockaddr*>(&peer), peer_len)
                                  << ")" << std::endl;
                    }
                }
            }

            // Check existing clients for data
            for (size_t i = 0; i < clients.size(); ++i) {
                if (clients[i].close_me) continue;
                socket_t s = clients[i].sock.get();
                if (!FD_ISSET(s, &read_set)) continue;

                char buf[1024];
                long long n = net::recv_some(s, buf, sizeof buf);
                if (n <= 0) {
                    clients[i].close_me = true;
                    continue;
                }
                clients[i].inbuf.append(buf, static_cast<size_t>(n));

                // Process all complete lines in inbuf
                for (;;) {
                    size_t pos = clients[i].inbuf.find('\n');
                    if (pos == std::string::npos) {
                        if (clients[i].inbuf.size() > MAX_LINE) {
                            send_line(s, "Error: line too long");
                            clients[i].close_me = true;
                        }
                        break;
                    }
                    std::string line = clients[i].inbuf.substr(0, pos);
                    clients[i].inbuf.erase(0, pos + 1);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.size() > MAX_LINE) {
                        send_line(s, "Error: line too long");
                        clients[i].close_me = true;
                        break;
                    }
                    handle_line(clients, i, line);
                    if (clients[i].close_me) break;
                }
            }

            // Remove closed clients and notify others
            for (size_t i = 0; i < clients.size();) {
                if (clients[i].close_me) {
                    std::string left_name = clients[i].name;
                    clients.erase(clients.begin() + static_cast<ptrdiff_t>(i));
                    std::cout << left_name << " left" << std::endl;
                    broadcast(clients, left_name + " left");
                } else {
                    ++i;
                }
            }
        }
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
