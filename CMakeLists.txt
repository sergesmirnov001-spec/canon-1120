cmake_minimum_required(VERSION 3.21)
project(canon_lbp_810_1120 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    add_compile_options(/W4)
endif()

set(LIBCAPT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/libcapt")
add_subdirectory("${LIBCAPT_DIR}" libcapt-build)

add_executable(capt_pwg_worker src/capt_pwg_worker.cpp)
target_include_directories(capt_pwg_worker PRIVATE src "${LIBCAPT_DIR}")
target_link_libraries(capt_pwg_worker PRIVATE libcapt setupapi)

add_executable(printpbm_usb src/printpbm_usb.cpp)
target_include_directories(printpbm_usb PRIVATE src "${LIBCAPT_DIR}")
target_link_libraries(printpbm_usb PRIVATE libcapt)

add_executable(getstatus_usb src/getstatus_usb.cpp)
target_include_directories(getstatus_usb PRIVATE src "${LIBCAPT_DIR}")
target_link_libraries(getstatus_usb PRIVATE libcapt)

add_executable(pwgdecode src/pwgdecode.cpp)
add_executable(rawstatus src/rawstatus.cpp)
add_executable(rawseq src/rawseq.cpp)
add_executable(worker_logger src/worker_logger.cpp)
