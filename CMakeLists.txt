cmake_minimum_required(VERSION 3.10)
project(os_lab5)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Put binaries next to each other (server launches ./Client)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

add_executable(Server server.cpp)
add_executable(Client client.cpp)
add_executable(TestRWMutex tests.cpp)

# On Windows the original lab uses named pipes; on macOS/Linux we use sockets (no extra libs needed).

find_package(Threads REQUIRED)
target_link_libraries(Server PRIVATE Threads::Threads)
target_link_libraries(TestRWMutex PRIVATE Threads::Threads)

enable_testing()
add_test(NAME RWMutexTest COMMAND TestRWMutex)
