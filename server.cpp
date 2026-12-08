#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif


#include "common.h"
#include "rwmutex.h"

static std::map<int, RWMutex*> record_locks;
static std::map<int, std::streamoff> record_offsets;
static std::string filename;

static std::string getExecutableDir() {
    char buf[4096];
#ifdef __APPLE__
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) == 0) {
        std::string p(buf);
        auto pos = p.find_last_of('/');
        if (pos != std::string::npos) return p.substr(0, pos);
    }
#endif
    if (getcwd(buf, sizeof(buf)) != nullptr) return std::string(buf);
    return ".";
}

static bool sendAll(int fd, const void* buf, size_t len) {
    const char* p = static_cast<const char*>(buf);
    size_t left = len;
    while (left > 0) {
        ssize_t n = ::send(fd, p, left, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        p += n;
        left -= static_cast<size_t>(n);
    }
    return true;
}

static bool recvAll(int fd, void* buf, size_t len) {
    char* p = static_cast<char*>(buf);
    size_t left = len;
    while (left > 0) {
        ssize_t n = ::recv(fd, p, left, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        p += n;
        left -= static_cast<size_t>(n);
    }
    return true;
}

static void PrintFile() {
    std::ifstream in(filename, std::ios::binary);
    if (!in) {
        std::cerr << "Не удалось открыть файл\n";
        return;
    }
    employee emp{};
    std::cout << "\n        Содержимое файла         \n";
    while (in.read(reinterpret_cast<char*>(&emp), sizeof(employee))) {
        std::cout << "ID: " << emp.num << " | Имя: " << emp.name << " | Часы: " << emp.hours << "\n";
    }
    std::cout << "\n\n";
}

static void handleClient(int client_fd) {
    Request req{};
    Response res{};

    while (recvAll(client_fd, &req, sizeof(Request))) {
        res = {};
        res.success = true;
        std::memset(res.error_msg, 0, sizeof(res.error_msg));

        if (req.cmd == CMD_QUIT) {
            sendAll(client_fd, &res, sizeof(Response));
            break;
        }

        auto it = record_offsets.find(req.id);
        if (it == record_offsets.end()) {
            res.success = false;
            std::snprintf(res.error_msg, sizeof(res.error_msg), "Запись не найдена");
            sendAll(client_fd, &res, sizeof(Response));
            continue;
        }

        std::streamoff offset = it->second;
        RWMutex* mtx = record_locks[req.id];

        switch (req.cmd) {
        case CMD_GET_FOR_READ: {
            mtx->RLock();
            std::ifstream in(filename, std::ios::binary);
            in.seekg(offset);
            in.read(reinterpret_cast<char*>(&res.emp), sizeof(employee));
            break;
        }
        case CMD_RELEASE_READ:
            mtx->RUnlock();
            break;
        case CMD_GET_FOR_MODIFY: {
            mtx->Lock();
            std::ifstream in(filename, std::ios::binary);
            in.seekg(offset);
            in.read(reinterpret_cast<char*>(&res.emp), sizeof(employee));
            break;
        }
        case CMD_SAVE_MODIFY: {
            std::fstream out(filename, std::ios::binary | std::ios::in | std::ios::out);
            out.seekp(offset);
            out.write(reinterpret_cast<const char*>(&req.emp), sizeof(employee));
            out.flush();
            break;
        }
        case CMD_RELEASE_MODIFY:
            mtx->Unlock();
            break;
        default:
            res.success = false;
            std::snprintf(res.error_msg, sizeof(res.error_msg), "Неизвестная команда");
            break;
        }

        if (!sendAll(client_fd, &res, sizeof(Response))) {
            break;
        }
    }
    ::close(client_fd);
}

static int makeLocalServer() {
    ::unlink(PIPE_NAME);
    int server_fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket");
        return -1;
    }
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", PIPE_NAME);
    if (::bind(server_fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        perror("bind");
        ::close(server_fd);
        return -1;
    }
    if (::listen(server_fd, 16) < 0) {
        perror("listen");
        ::close(server_fd);
        return -1;
    }
    return server_fd;
}

static int makeTcpServer(const char* port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    addrinfo* res = nullptr;
    int rc = getaddrinfo(nullptr, port, &hints, &res);
    if (rc != 0) {
        std::cerr << "getaddrinfo: " << gai_strerror(rc) << "\n";
        return -1;
    }
    int server_fd = -1;
    for (addrinfo* p = res; p; p = p->ai_next) {
        server_fd = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (server_fd < 0) continue;
        int yes = 1;
        setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        if (::bind(server_fd, p->ai_addr, p->ai_addrlen) == 0) {
            break;
        }
        ::close(server_fd);
        server_fd = -1;
    }
    freeaddrinfo(res);
    if (server_fd < 0) {
        perror("bind");
        return -1;
    }
    if (::listen(server_fd, 16) < 0) {
        perror("listen");
        ::close(server_fd);
        return -1;
    }
    return server_fd;
}

int main(int argc, char* argv[]) {
#ifdef SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);
#endif
    bool tcpMode = false;
    const char* tcpPort = DEFAULT_TCP_PORT;
    if (argc >= 2 && std::string(argv[1]) == "--tcp") {
        tcpMode = true;
        if (argc >= 3) tcpPort = argv[2];
    }

    std::cout << "Введите имя файла: ";
    std::cin >> filename;

    int num_records = 0;
    while (true) {
        std::cout << "Введите количество сотрудников: ";
        if (std::cin >> num_records && num_records > 0) break;
        std::cin.clear();
        std::cin.ignore(10000, '\n');
        std::cout << "Ошибка ввода. Введите натуральное число\n";
    }

    {
        std::ofstream out(filename, std::ios::binary | std::ios::trunc);
        if (!out) {
            std::cerr << "Не удалось создать файл\n";
            return 1;
        }
        for (int i = 0; i < num_records; ++i) {
            employee emp{};
            std::cout << "Сотрудник " << i + 1 << ":\n";
            while (true) {
                std::cout << "ID (>0): ";
                if (std::cin >> emp.num && emp.num > 0) break;
                std::cin.clear();
                std::cin.ignore(10000, '\n');
                std::cout << "Ошибка! Введите натуральное число\n";
            }
            while (true) {
                std::cout << "Имя (до 9 символов): ";
                if (std::cin >> emp.name) {
                    emp.name[9] = '\0';
                    break;
                }
                std::cin.clear();
                std::cin.ignore(10000, '\n');
            }
            while (true) {
                std::cout << "Часы (>= 0): ";
                if (std::cin >> emp.hours && emp.hours >= 0) break;
                std::cin.clear();
                std::cin.ignore(10000, '\n');
                std::cout << "Ошибка! Введите неотрицательное число\n";
            }
            out.write(reinterpret_cast<const char*>(&emp), sizeof(employee));
        }
    }

    PrintFile();
    {
        std::ifstream in(filename, std::ios::binary);
        employee emp{};
        std::streamoff current_offset = 0;
        while (in.read(reinterpret_cast<char*>(&emp), sizeof(employee))) {
            record_offsets[emp.num] = current_offset;
            record_locks[emp.num] = new RWMutex();
            current_offset += static_cast<std::streamoff>(sizeof(employee));
        }
    }

    int num_clients = 0;
    while (true) {
        std::cout << "Введите количество процессов-клиентов (> 0): ";
        if (std::cin >> num_clients && num_clients > 0) break;
        std::cin.clear();
        std::cin.ignore(10000, '\n');
        std::cout << "Ошибка ввода! Введите положительное целое число\n";
    }

    int server_fd = -1;
    if (tcpMode) {
        server_fd = makeTcpServer(tcpPort);
        if (server_fd < 0) return 1;
        std::cout << "Сервер запущен в TCP-режиме (доп. задание). Порт: " << tcpPort << "\n";
        std::cout << "Запустите клиент(ов): ./Client --tcp <IP_СЕРВЕРА> " << tcpPort << "\n";
    } else {
        server_fd = makeLocalServer();
        if (server_fd < 0) return 1;
        std::cout << "Сервер запущен (локальный режим, именованный канал/UNIX socket).\n";
    }

    std::cout << "Ожидание подключений от " << num_clients << " клиент(ов)...\n";
    if (!tcpMode) {
#ifdef __APPLE__
        std::string dir = getExecutableDir();
        for (int i = 0; i < num_clients; ++i) {
            std::string cmd = "osascript -e 'tell application \"Terminal\" to do script \"cd \\\""
                + dir + "\\\" && ./Client\\\"' >/dev/null 2>&1 &";
            std::system(cmd.c_str());
        }
        std::cout << "Клиенты запущены в новых окнах Terminal.\n";
        std::cout << "(Если окна не появились, запустите вручную: ./Client)\n";
#else
        std::cout << "Запустите ./Client в отдельных терминалах (из этой же папки).\n";
#endif
    }
    std::vector<pthread_t> threads;
    for (int i = 0; i < num_clients; ++i) {
        int client_fd = ::accept(server_fd, nullptr, nullptr);
        if (client_fd < 0) {
            perror("accept");
            continue;
        }
        std::cout << "Клиент " << (i + 1) << " подключился.\n";
        pthread_t tid;
        int* pfd = new int(client_fd);
        if (pthread_create(&tid, nullptr, [](void* arg) -> void* {
                int fd = *static_cast<int*>(arg);
                delete static_cast<int*>(arg);
                handleClient(fd);
                return nullptr;
            }, pfd) == 0) {
            threads.push_back(tid);
        } else {
            delete pfd;
            ::close(client_fd);
        }
    }

    for (pthread_t tid : threads) {
        pthread_join(tid, nullptr);
    }

    ::close(server_fd);
    if (!tcpMode) {
        ::unlink(PIPE_NAME);
    }

    std::cout << "\nВсе клиенты завершили работу\n";
    PrintFile();

    for (auto& pair : record_locks) delete pair.second;
    record_locks.clear();

    std::cout << "Нажмите Enter для завершения сервера (команда завершения)...";
    std::cin.ignore(10000, '\n');
    std::cin.get();
    return 0;
}
