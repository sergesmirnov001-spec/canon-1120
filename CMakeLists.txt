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

# Embed the worker into the IPP server so the release is one self-contained exe.
set(WORKER_EMBED "${CMAKE_CURRENT_BINARY_DIR}/capt_pwg_worker_embed.exe")
add_custom_command(
    OUTPUT "${WORKER_EMBED}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:capt_pwg_worker>" "${WORKER_EMBED}"
    DEPENDS capt_pwg_worker
    VERBATIM)
add_custom_target(capt_worker_embed DEPENDS "${WORKER_EMBED}")
add_dependencies(capt_worker_embed capt_pwg_worker)

set(WORKER_RC "${CMAKE_CURRENT_BINARY_DIR}/capt_ipp_server.rc")
set(INSTALL_PS1 "${CMAKE_CURRENT_SOURCE_DIR}/scripts/install-ipp-server.ps1")
set(UNINSTALL_PS1 "${CMAKE_CURRENT_SOURCE_DIR}/scripts/uninstall-ipp-server.ps1")
file(WRITE "${WORKER_RC}"
    "101 RCDATA \"${WORKER_EMBED}\"\n"
    "102 RCDATA \"${INSTALL_PS1}\"\n"
    "103 RCDATA \"${UNINSTALL_PS1}\"\n")
set_source_files_properties("${WORKER_RC}" PROPERTIES OBJECT_DEPENDS "${WORKER_EMBED};${INSTALL_PS1};${UNINSTALL_PS1}")

add_executable(capt_ipp_server src/capt_ipp_server.cpp "${WORKER_RC}")
target_link_libraries(capt_ipp_server PRIVATE ws2_32 shell32 advapi32)
add_dependencies(capt_ipp_server capt_worker_embed)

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
