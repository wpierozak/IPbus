add_executable(ipbus-cli main.cpp)

target_compile_features(ipbus-cli PRIVATE cxx_std_20)
target_link_libraries(ipbus-cli
    PRIVATE ipbus
    PRIVATE ${IPBUS_SPDLOG_TARGET}
)
target_compile_options(ipbus-cli PRIVATE -Wall -Wextra -Wpedantic)
