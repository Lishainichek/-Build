#pragma once

#include <httplib.h>
#include <json.hpp>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace fs = std::filesystem;
using Json = nlohmann::json;

constexpr std::size_t MaxFileSize = 10 * 1024 * 1024;
constexpr auto JsonType = "application/json; charset=utf-8";

inline std::string env(const char* name, const char* fallback) {
    const char* value = std::getenv(name);
    return value ? value : fallback;
}

inline void reply(httplib::Response& response, int status, const Json& data) {
    response.status = status;
    response.set_content(data.dump(), JsonType);
}

inline void error(httplib::Response& response, int status, const char* code,
                  const char* message) {
    reply(response, status, {{"error", code}, {"message", message}});
}

inline bool validId(std::string_view value) {
    return value.size() == 32 && value.find_first_not_of("0123456789abcdef") == value.npos;
}

inline bool validAssignment(std::string_view value) {
    return !value.empty() && value.size() <= 64 &&
        value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                "0123456789_-") == value.npos;
}

inline std::string trim(std::string_view value) {
    const auto start = value.find_first_not_of(" \t\r\n");
    if (start == value.npos) {
        return {};
    }
    return std::string(value.substr(start, value.find_last_not_of(" \t\r\n") - start + 1));
}

inline bool validText(std::string_view value, std::size_t maxBytes) {
    if (value.empty() || value.size() > maxBytes ||
        std::any_of(value.begin(), value.end(), [](unsigned char ch) {
            return ch < 32 || ch == 127;
        })) {
        return false;
    }

    try {
        Json(std::string(value)).dump();
        return true;
    } catch (const Json::type_error&) {
        return false;
    }
}

inline std::string readFile(const fs::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size < 0) {
        throw std::runtime_error("Can't open " + path.string());
    }
    std::string data(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    if (!input.read(data.data(), static_cast<std::streamsize>(data.size()))) {
        throw std::runtime_error("Can't read " + path.string());
    }
    return data;
}

inline void writeFile(const fs::path& path, const std::string& data) {
    auto temporary = path;
    temporary += ".tmp";
    try {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output.exceptions(std::ios::failbit | std::ios::badbit);
        output.write(data.data(), static_cast<std::streamsize>(data.size()));
        output.close();
        fs::rename(temporary, path);
    } catch (...) {
        std::error_code ignored;
        fs::remove(temporary, ignored);
        throw;
    }
}

inline void setTimeouts(httplib::Client& client, int seconds) {
    client.set_connection_timeout(2);
    client.set_read_timeout(seconds);
    client.set_write_timeout(5);
    client.set_max_timeout(std::chrono::seconds(seconds + 2));
}

inline int serve(httplib::Server& server, const char* name, const char* defaultPort,
                 std::size_t maxBodySize) {
    server.new_task_queue = [] { return new httplib::ThreadPool(8, 32); };
    server.set_payload_max_length(maxBodySize);
    server.set_read_timeout(10);
    server.set_write_timeout(10);
    server.set_error_handler([](const httplib::Request&, httplib::Response& response) {
        if (!response.body.empty()) {
            return;
        }
        switch (response.status) {
            case 400:
                error(response, 400, "bad_request", "Некорректный запрос.");
                break;
            case 404:
                error(response, 404, "not_found", "Такого адреса нет.");
                break;
            case 413:
                error(response, 413, "file_too_large", "Лимит файла — 10 МиБ.");
                break;
            default:
                error(response, response.status, "http_error", "Запрос не выполнен.");
        }
    });
    server.set_exception_handler([](const httplib::Request&, httplib::Response& response,
                                    std::exception_ptr failure) {
        try {
            std::rethrow_exception(failure);
        } catch (const std::exception& exception) {
            std::cerr << exception.what() << '\n';
        } catch (...) {
            std::cerr << "Unexpected exception\n";
        }
        error(response, 500, "internal_error", "В сервисе произошла внутренняя ошибка.");
    });

    const auto host = env("BIND_ADDRESS", "127.0.0.1");
    const auto port = std::stoi(env("PORT", defaultPort));
    std::cout << name << " on " << host << ':' << port << std::endl;
    if (!server.listen(host, port)) {
        std::cerr << "Can't listen on " << host << ':' << port << '\n';
        return 1;
    }
    return 0;
}
