#pragma once
#include <cstddef>
struct employee {
    int num;
    char name[10];
    double hours;
};

enum Command {
    CMD_GET_FOR_READ = 1,
    CMD_RELEASE_READ = 2,
    CMD_GET_FOR_MODIFY = 3,
    CMD_SAVE_MODIFY = 4,
    CMD_RELEASE_MODIFY = 5,
    CMD_QUIT = 6
};

struct Request {
    Command cmd;
    int id;
    employee emp;
};

struct Response {
    bool success;
    char error_msg[50];
    employee emp;
};

inline const char* PIPE_NAME = "/tmp/os_lab5_pipe.sock";
inline const char* DEFAULT_TCP_PORT = "5050";
