#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <format>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include "IPbusMaster.h"
#include "IPbusRequest.h"
#include "IPbusResponse.h"

namespace {

enum class Operation {
    Status,
    Read,
    Write,
    NonIncrementingRead,
    NonIncrementingWrite,
    RMWbits,
    RMWsum,
    ConfigurationRead,
    ConfigurationWrite,
};

struct Endpoint {
    std::string host;
    uint16_t port{};
};

void printUsage(std::ostream& os, std::string_view prog) {
    os << std::format(
        "Usage: {} [options] <address:port> <operation> [hex_args...]\n"
        "\n"
        "Options:\n"
        "  -h, --help          Show this help message\n"
        "  -t, --timeout <ms>  Set transceive timeout in ms (default: 2000)\n"
        "  -v, --verbose       Enable verbose (debug) logging on stderr\n"
        "\n"
        "Operations (all numeric arguments are 32-bit hex, with or without 0x):\n"
        "  status                             Check device availability\n"
        "  read | r      <addr> [count=1]     Incrementing read (count: 1..ff)\n"
        "  write | w     <addr> <w0> [w1...]  Incrementing write (1..255 words)\n"
        "  nread | nr    <addr> [count=1]     Non-incrementing read\n"
        "  nwrite | nw   <addr> <w0> [w1...]  Non-incrementing write\n"
        "  rmwbits       <addr> <and> <or>    Read-modify-write bits\n"
        "  rmwsum        <addr> <addend>      Read-modify-write sum\n"
        "  cfgread | cr  <addr> [count=1]     Configuration space read\n"
        "  cfgwrite | cw <addr> <w0> [w1...]  Configuration space write\n",
        prog);
}

[[nodiscard]] std::string toLower(std::string_view sv) {
    std::string out(sv);
    std::ranges::transform(out, out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

[[nodiscard]] std::optional<uint32_t> parseDecimalU32(std::string_view sv) {
    if (sv.empty()) {
        return std::nullopt;
    }
    uint32_t value = 0;
    const auto* begin = sv.data();
    const auto* end = sv.data() + sv.size();
    auto [ptr, ec] = std::from_chars(begin, end, value, 10);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] std::optional<uint32_t> parseHex32(std::string_view sv) {
    if (sv.starts_with("0x") || sv.starts_with("0X")) {
        sv.remove_prefix(2);
    }
    if (sv.empty()) {
        return std::nullopt;
    }
    uint32_t value = 0;
    const auto* begin = sv.data();
    const auto* end = sv.data() + sv.size();
    auto [ptr, ec] = std::from_chars(begin, end, value, 16);
    if (ec != std::errc{} || ptr != end) {
        return std::nullopt;
    }
    return value;
}

[[nodiscard]] std::optional<Endpoint> parseEndpoint(std::string_view sv) {
    const auto colon = sv.rfind(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 >= sv.size()) {
        return std::nullopt;
    }

    const auto host = sv.substr(0, colon);
    const auto portStr = sv.substr(colon + 1);

    asio::error_code ec;
    asio::ip::make_address_v4(host, ec);
    if (ec) {
        return std::nullopt;
    }

    const auto port = parseDecimalU32(portStr);
    if (!port || *port == 0 || *port > 65535) {
        return std::nullopt;
    }

    return Endpoint{std::string(host), static_cast<uint16_t>(*port)};
}

[[nodiscard]] std::optional<Operation> parseOperation(std::string_view sv) {
    const auto op = toLower(sv);
    if (op == "status") return Operation::Status;
    if (op == "read" || op == "r") return Operation::Read;
    if (op == "write" || op == "w") return Operation::Write;
    if (op == "nread" || op == "nr" || op == "non_inc_read") return Operation::NonIncrementingRead;
    if (op == "nwrite" || op == "nw" || op == "non_inc_write") return Operation::NonIncrementingWrite;
    if (op == "rmwbits") return Operation::RMWbits;
    if (op == "rmwsum") return Operation::RMWsum;
    if (op == "cfgread" || op == "cr" || op == "config_read") return Operation::ConfigurationRead;
    if (op == "cfgwrite" || op == "cw" || op == "config_write") return Operation::ConfigurationWrite;
    return std::nullopt;
}

[[nodiscard]] ipbus::enums::transactions::TransactionType toTransactionType(Operation op) {
    using enum ipbus::enums::transactions::TransactionType;
    switch (op) {
        case Operation::Read:                 return Read;
        case Operation::Write:                return Write;
        case Operation::NonIncrementingRead:  return NonIncrementingRead;
        case Operation::NonIncrementingWrite: return NonIncrementingWrite;
        case Operation::RMWbits:              return RMWbits;
        case Operation::RMWsum:               return RMWsum;
        case Operation::ConfigurationRead:    return ConfigurationRead;
        case Operation::ConfigurationWrite:   return ConfigurationWrite;
        case Operation::Status:               return Read; // unused
    }
    return Read;
}

} // namespace

int main(int argc, char* argv[]) {
    const std::string_view prog = (argc > 0 && argv[0]) ? argv[0] : "ipbus-cli";

    uint32_t timeoutMs = 2000;
    bool verbose = false;

    int idx = 1;
    while (idx < argc) {
        const std::string_view arg = argv[idx];
        if (arg == "-h" || arg == "--help") {
            printUsage(std::cout, prog);
            return 0;
        }
        if (arg == "-v" || arg == "--verbose") {
            verbose = true;
            ++idx;
            continue;
        }
        if (arg == "-t" || arg == "--timeout") {
            if (idx + 1 >= argc) {
                std::cerr << "Error: missing value for " << arg << '\n';
                return 2;
            }
            const auto parsed = parseDecimalU32(argv[idx + 1]);
            if (!parsed || *parsed == 0) {
                std::cerr << "Error: invalid timeout '" << argv[idx + 1] << "'\n";
                return 2;
            }
            timeoutMs = *parsed;
            idx += 2;
            continue;
        }
        if (arg == "--") {
            ++idx;
            break;
        }
        if (arg.starts_with('-')) {
            std::cerr << "Error: unknown option '" << arg << "'\n";
            printUsage(std::cerr, prog);
            return 2;
        }
        break;
    }

    if (argc - idx < 2) {
        std::cerr << "Error: expected <address:port> <operation> [hex_args...]\n";
        printUsage(std::cerr, prog);
        return 2;
    }

    const auto endpoint = parseEndpoint(argv[idx]);
    if (!endpoint) {
        std::cerr << "Error: invalid endpoint '" << argv[idx] << "' (expected <ipv4:port>)\n";
        return 2;
    }

    const auto operation = parseOperation(argv[idx + 1]);
    if (!operation) {
        std::cerr << "Error: unknown operation '" << argv[idx + 1] << "'\n";
        printUsage(std::cerr, prog);
        return 2;
    }

    std::vector<uint32_t> hexArgs;
    hexArgs.reserve(static_cast<size_t>(argc - idx - 2));
    for (int i = idx + 2; i < argc; ++i) {
        const auto val = parseHex32(argv[i]);
        if (!val) {
            std::cerr << "Error: invalid 32-bit hex argument '" << argv[i] << "'\n";
            return 2;
        }
        hexArgs.push_back(*val);
    }

    // Validate argument counts before opening socket / checking status
    uint32_t address = 0;
    uint8_t nWords = 1;
    std::vector<uint32_t> writeData;

    switch (*operation) {
        case Operation::Status:
            if (!hexArgs.empty()) {
                std::cerr << "Error: 'status' takes no arguments\n";
                return 2;
            }
            break;

        case Operation::Read:
        case Operation::NonIncrementingRead:
        case Operation::ConfigurationRead:
            if (hexArgs.empty() || hexArgs.size() > 2) {
                std::cerr << "Error: read operation expects <addr> [count]\n";
                return 2;
            }
            address = hexArgs[0];
            if (hexArgs.size() == 2) {
                if (hexArgs[1] == 0 || hexArgs[1] > 255) {
                    std::cerr << "Error: word count must be in 0x1..0xff\n";
                    return 2;
                }
                nWords = static_cast<uint8_t>(hexArgs[1]);
            }
            break;

        case Operation::Write:
        case Operation::NonIncrementingWrite:
        case Operation::ConfigurationWrite:
            if (hexArgs.size() < 2) {
                std::cerr << "Error: write operation expects <addr> <word0> [word1...]\n";
                return 2;
            }
            if (hexArgs.size() - 1 > 255) {
                std::cerr << "Error: write supports at most 255 words per transaction\n";
                return 2;
            }
            address = hexArgs[0];
            writeData.assign(hexArgs.begin() + 1, hexArgs.end());
            nWords = static_cast<uint8_t>(writeData.size());
            break;

        case Operation::RMWbits:
            if (hexArgs.size() != 3) {
                std::cerr << "Error: 'rmwbits' expects <addr> <and_mask> <or_mask>\n";
                return 2;
            }
            address = hexArgs[0];
            writeData = {hexArgs[1], hexArgs[2]};
            nWords = 1;
            break;

        case Operation::RMWsum:
            if (hexArgs.size() != 2) {
                std::cerr << "Error: 'rmwsum' expects <addr> <addend>\n";
                return 2;
            }
            address = hexArgs[0];
            writeData = {hexArgs[1]};
            nWords = 1;
            break;
    }

    // Route library logs to stderr so stdout only contains operation output.
    auto logger = spdlog::stderr_color_mt("ipbus-cli");
    spdlog::set_default_logger(logger);
    spdlog::set_level(verbose ? spdlog::level::debug : spdlog::level::warn);

    try {
        asio::io_context io;
        ipbus::IPbusMaster master(io, endpoint->host, 0, endpoint->port);
        master.setTimeout(std::chrono::milliseconds{timeoutMs});

        if (*operation == Operation::Status) {
            if (master.isIPbusOK()) {
                std::cout << "OK\n";
                return 0;
            }
            std::cerr << std::format("Error: device {}:{} is not available\n", endpoint->host, endpoint->port);
            return 1;
        }

        if (!master.isIPbusOK()) {
            std::cerr << std::format("Error: device {}:{} is not available\n", endpoint->host, endpoint->port);
            return 1;
        }

        ipbus::IPbusRequest request;
        ipbus::IPbusResponse response;
        std::vector<uint32_t> readData;

        const auto txType = toTransactionType(*operation);

        switch (*operation) {
            case Operation::Read:
            case Operation::NonIncrementingRead:
            case Operation::ConfigurationRead:
                readData.resize(nWords, 0);
                request.addTransaction(txType, address, nullptr, readData.data(), nWords);
                break;

            case Operation::Write:
            case Operation::NonIncrementingWrite:
            case Operation::ConfigurationWrite:
                request.addTransaction(txType, address, writeData.data(), nullptr, nWords);
                break;

            case Operation::RMWbits:
            case Operation::RMWsum:
                readData.resize(1, 0);
                request.addTransaction(txType, address, writeData.data(), readData.data(), 1);
                break;

            case Operation::Status:
                break;
        }

        if (!master.transceive(request, response)) {
            return 1;
        }

        for (const uint32_t word : std::span<const uint32_t>{readData}) {
            std::cout << std::format("0x{:08x}\n", word);
        }
        return 0;

    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << '\n';
        return 1;
    }
}
