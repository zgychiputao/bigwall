cmake_minimum_required(VERSION 3.16)

project(BigWallBackend LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(bigwall_server
    src/main.cpp
)

target_include_directories(bigwall_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
)

find_package(Threads REQUIRED)
target_link_libraries(bigwall_server PRIVATE Threads::Threads)

find_package(SQLite3 REQUIRED)

target_sources(bigwall_server PRIVATE
    src/Database.cpp
)

target_include_directories(bigwall_server PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(bigwall_server PRIVATE
    SQLite::SQLite3
)
find_package(OpenSSL REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)

target_sources(bigwall_server PRIVATE src/Accounts.cpp)
target_link_libraries(bigwall_server PRIVATE OpenSSL::Crypto PkgConfig::JSONC)
target_compile_definitions(bigwall_server PRIVATE
    BIGWALL_DEFAULT_DATABASE="${CMAKE_CURRENT_SOURCE_DIR}/data/bigwall.db"
)
