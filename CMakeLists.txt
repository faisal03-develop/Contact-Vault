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
    src/os/AtomicFile.cpp
    src/os/InstanceLock.cpp
    src/os/Paths.cpp
    src/os/SignalPipe.cpp
    src/os/Worker.cpp
    src/repo/ContactRepository.cpp
    src/services/BackupService.cpp
    src/services/ContactService.cpp
    src/services/CsvService.cpp
    src/services/GroupService.cpp
    src/services/StatsService.cpp
    src/ui/Console.cpp
    src/ui/ContactScreens.cpp
    src/ui/DataScreens.cpp
    src/ui/GroupScreens.cpp
    src/ui/LineReader.cpp
    src/ui/Terminal.cpp
    src/util/Config.cpp
    src/util/Csv.cpp
    src/util/Logger.cpp
    src/util/Validation.cpp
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

    add_executable(contactvault_os_tests tests/os_tests.cpp)
    target_link_libraries(contactvault_os_tests PRIVATE contactvault_core)
    add_test(NAME os_tests COMMAND contactvault_os_tests)

    add_executable(contactvault_contact_tests tests/contact_tests.cpp)
    target_link_libraries(contactvault_contact_tests PRIVATE contactvault_core)
    add_test(NAME contact_tests COMMAND contactvault_contact_tests)

    add_executable(contactvault_data_tests tests/data_tests.cpp)
    target_link_libraries(contactvault_data_tests PRIVATE contactvault_core)
    add_test(NAME data_tests COMMAND contactvault_data_tests)
endif()
