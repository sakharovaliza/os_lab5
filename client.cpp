#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <limits>
#include <string>

#include "common.h"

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

static bool transact(int fd, Request& req, Response& res) {
    if (!sendAll(fd, &req, sizeof(Request))) return false;
    if (!recvAll(fd, &res, sizeof(Response))) return false;
    return true;
}

static void waitEnter(const std::string& prompt) {
    std::cout << prompt << std::flush;
    std::string line;
    std::getline(std::cin, line);
    if (line.empty()) {
        std::getline(std::cin, line);
    }
}

static int connectLocal() {
    int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", PIPE_NAME);

    for (int i = 0; i < 50; ++i) {
        if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
            return fd;
        }
        usleep(100000);
    }
    std::cerr << "Не удалось подключиться к серверу (локальный режим).\n";
    std::cerr << "Убедитесь, что Server запущен.\n";
    ::close(fd);
    return -1;
}

static int connectTcp(const char* host, const char* port) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    addrinfo* res = nullptr;
    int rc = getaddrinfo(host, port, &hints, &res);
    if (rc != 0) {
        std::cerr << "getaddrinfo: " << gai_strerror(rc) << "\n";
        return -1;
    }
    int fd = -1;
    for (addrinfo* p = res; p; p = p->ai_next) {
        fd = ::socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        if (::connect(fd, p->ai_addr, p->ai_addrlen) == 0) {
            break;
        }
        ::close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        std::cerr << "Не удалось подключиться к серверу " << host << ":" << port << "\n";
    }
    return fd;
}

int main(int argc, char* argv[]) {
#ifdef SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);
#endif
    bool tcpMode = false;
    const char* host = "127.0.0.1";
    const char* port = DEFAULT_TCP_PORT;
    if (argc >= 2 && std::string(argv[1]) == "--tcp") {
        tcpMode = true;
        if (argc >= 3) host = argv[2];
        if (argc >= 4) port = argv[3];
    }

    int fd = -1;
    if (tcpMode) {
        std::cout << "Подключение к серверу " << host << ":" << port << " (TCP)...\n";
        fd = connectTcp(host, port);
    } else {
        fd = connectLocal();
    }
    if (fd < 0) return 1;

    Request req{};
    Response res{};

    while (true) {
        std::cout << "\n1. Чтение записи\n2. Модификация записи\n3. Выход\nВыберите действие (1-3): ";
        int choice = 0;
        if (!(std::cin >> choice) || choice < 1 || choice > 3) {
            std::cin.clear();
            std::cin.ignore(10000, '\n');
            std::cout << "Ошибка! Введите цифру 1, 2 или 3\n";
            continue;
        }

        if (choice == 1) {
            while (true) {
                std::cout << "Введите ID сотрудника: ";
                if (std::cin >> req.id) break;
                std::cin.clear();
                std::cin.ignore(10000, '\n');
                std::cout << "Ошибка! Ожидается число\n";
            }
            req.cmd = CMD_GET_FOR_READ;
            if (!transact(fd, req, res)) {
                std::cerr << "Соединение потеряно\n";
                break;
            }
            if (!res.success) {
                std::cout << "Ошибка: " << res.error_msg << "\n";
                continue;
            }

            std::cout << "Данные: " << res.emp.name << " | " << res.emp.hours << " ч\n";
            waitEnter("Нажмите Enter для завершения доступа...");

            req.cmd = CMD_RELEASE_READ;
            if (!transact(fd, req, res)) {
                std::cerr << "Соединение потеряно\n";
                break;
            }
            std::cout << "Доступ освобожден\n";

        } else if (choice == 2) {
            while (true) {
                std::cout << "Введите ID сотрудника: ";
                if (std::cin >> req.id) break;
                std::cin.clear();
                std::cin.ignore(10000, '\n');
                std::cout << "Ошибка! Ожидается число\n";
            }
            req.cmd = CMD_GET_FOR_MODIFY;
            if (!transact(fd, req, res)) {
                std::cerr << "Соединение потеряно\n";
                break;
            }
            if (!res.success) {
                std::cout << "Ошибка: " << res.error_msg << "\n";
                continue;
            }

            std::cout << "Текущие данные: " << res.emp.name << " | " << res.emp.hours << " ч\n";
            req.emp = res.emp;
            req.emp.num = req.id;

            std::cout << "Новое имя (до 9 символов): ";
            std::cin >> req.emp.name;
            req.emp.name[9] = '\0';

            while (true) {
                std::cout << "Новые часы (>= 0): ";
                if (std::cin >> req.emp.hours && req.emp.hours >= 0) break;
                std::cin.clear();
                std::cin.ignore(10000, '\n');
                std::cout << "Ошибка! Введите неотрицательное число\n";
            }

            waitEnter("Нажмите Enter для отправки данных на сервер...");

            req.cmd = CMD_SAVE_MODIFY;
            if (!transact(fd, req, res)) {
                std::cerr << "Соединение потеряно\n";
                break;
            }
            std::cout << "Данные сохранены\n";

            waitEnter("Нажмите Enter для завершения доступа...");

            req.cmd = CMD_RELEASE_MODIFY;
            if (!transact(fd, req, res)) {
                std::cerr << "Соединение потеряно\n";
                break;
            }
            std::cout << "Доступ освобожден\n";

        } else if (choice == 3) {
            req.cmd = CMD_QUIT;
            transact(fd, req, res);
            break;
        }
    }

    ::close(fd);
    return 0;
}
