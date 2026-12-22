cmake_minimum_required(VERSION 3.20)

project(ContactVault VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(SQLite3 REQUIRED)
find_package(Threads REQUIRED)

# Core library: everything except main(), so tests link the same code.
add_library(contactvault_core
    src/db/Connection.cpp
    src/db/Statement.cpp
    src/db/Transaction.cpp
    src/db/Migrations.cpp
    src/os/Paths.cpp
)
target_include_directories(contactvault_core PUBLIC include)
target_link_libraries(contactvault_core PUBLIC SQLite::SQLite3 Threads::Threads)
target_compile_options(contactvault_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow)

add_executable(contactvault src/main.cpp)
target_link_libraries(contactvault PRIVATE contactvault_core)
target_compile_definitions(contactvault PRIVATE CONTACTVAULT_VERSION="${PROJECT_VERSION}")
target_compile_options(contactvault PRIVATE -Wall -Wextra -Wpedantic -Wshadow)

option(CONTACTVAULT_BUILD_TESTS "Build tests" ON)
if(CONTACTVAULT_BUILD_TESTS)
    enable_testing()
    add_executable(contactvault_tests tests/db_tests.cpp)
    target_link_libraries(contactvault_tests PRIVATE contactvault_core)
    add_test(NAME db_tests COMMAND contactvault_tests)
endif()
