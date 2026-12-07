#include "common.hpp"

#include <mutex>
#include <random>

std::string newArtifactId() {
    constexpr char hex[] = "0123456789abcdef";
    std::random_device random;
    std::string id;
    for (int i = 0; i < 16; ++i) {
        const auto byte = random() & 255U;
        id += hex[byte >> 4];
        id += hex[byte & 15U];
    }
    return id;
}

int main() {
    const fs::path directory = env("DATA_DIR", "data/store");
    fs::create_directories(directory);
    std::mutex writeMutex;

    httplib::Server server;
    server.Post("/artifacts", [&](const httplib::Request& request, httplib::Response& response) {
        if (request.get_header_value("Content-Type") != "application/octet-stream") {
            error(response, 415, "invalid_content_type", "Ожидается application/octet-stream.");
            return;
        }
        std::string id;
        {
            std::lock_guard lock(writeMutex);
            do {
                id = newArtifactId();
            } while (fs::exists(directory / id));
            writeFile(directory / id, request.body);
        }
        reply(response, 201, {{"artifact_id", id}});
    });

    server.Get(R"(/artifacts/([0-9a-f]{32}))", [&](const httplib::Request& request,
                                                 httplib::Response& response) {
        const auto path = directory / request.matches[1].str();
        if (!fs::is_regular_file(path)) {
            error(response, 404, "artifact_not_found", "Файл не найден.");
            return;
        }
        response.set_content(readFile(path), "application/octet-stream");
    });

    return serve(server, "Store", "8081", MaxFileSize);
}
