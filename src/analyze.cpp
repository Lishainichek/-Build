#include "build_check.hpp"
#include "common.hpp"

#include <clocale>
#include <mutex>
#include <vector>

bool validMetadata(const Json& data) {
    if (!data.is_object()) {
        return false;
    }
    for (const auto* key : {"artifact_id", "student", "assignment_id", "submitted_at", "filename"}) {
        if (!data.contains(key) || !data[key].is_string()) {
            return false;
        }
    }
    return validId(data["artifact_id"].get_ref<const std::string&>()) &&
           validAssignment(data["assignment_id"].get_ref<const std::string&>()) &&
           validText(data["student"].get_ref<const std::string&>(), 160) &&
           validText(data["filename"].get_ref<const std::string&>(), 255) &&
           validText(data["submitted_at"].get_ref<const std::string&>(), 20);
}

int main() {
    std::setlocale(LC_CTYPE, "");
    const fs::path directory = env("DATA_DIR", "data/analyze");
    fs::create_directories(directory);
    const auto storeUrl = env("STORE_URL", "http://127.0.0.1:8081");
    std::mutex writeMutex;

    httplib::Server server;
    server.Post("/reports", [&](const httplib::Request& request, httplib::Response& response) {
        auto report = Json::parse(request.body, nullptr, false);
        if (!validMetadata(report)) {
            error(response, 400, "invalid_metadata", "Некорректные данные сдачи.");
            return;
        }

        const auto id = report["artifact_id"].get<std::string>();
        httplib::Client store(storeUrl);
        setTimeouts(store, 5);
        store.set_payload_max_length(MaxFileSize);
        const auto artifact = store.Get("/artifacts/" + id);
        if (!artifact) {
            reply(response, 503, {{"error", "service_unavailable"}, {"service", "store"},
                {"message", "Сервис store недоступен или не ответил вовремя."}});
            return;
        }
        if (artifact->status != 200) {
            reply(response, 502, {{"error", "artifact_unavailable"}, {"service", "store"},
                {"message", "Не удалось получить сохранённый файл."}});
            return;
        }

        const auto check = checkBuild(report["filename"].get<std::string>(), artifact->body);
        report["submission_id"] = id;
        report["status"] = check.success ? "passed" : "failed";
        report["success"] = check.success;
        report["size_bytes"] = artifact->body.size();
        report["details"] = check.details;
        const auto path = directory / (id + ".json");
        {
            std::lock_guard lock(writeMutex);
            if (fs::exists(path)) {
                error(response, 409, "report_exists", "Для этой сдачи уже есть отчёт.");
                return;
            }
            writeFile(path, report.dump(2));
        }
        reply(response, 201, report);
    });

    server.Get(R"(/reports/([0-9a-f]{32}))", [&](const httplib::Request& request,
                                               httplib::Response& response) {
        const auto path = directory / (request.matches[1].str() + ".json");
        if (!fs::is_regular_file(path)) {
            error(response, 404, "report_not_found", "Отчёт не найден.");
            return;
        }
        response.set_content(readFile(path), JsonType);
    });

    server.Get(R"(/assignments/([A-Za-z0-9_-]{1,64})/reports)", [&](
        const httplib::Request& request, httplib::Response& response) {
        const auto assignment = request.matches[1].str();
        std::vector<Json> reports;
        std::size_t passed = 0;
        for (const auto& file : fs::directory_iterator(directory)) {
            if (!file.is_regular_file() || file.path().extension() != ".json") {
                continue;
            }
            auto report = Json::parse(readFile(file.path()));
            if (report.at("assignment_id") == assignment) {
                passed += report.at("success").get<bool>();
                reports.push_back(std::move(report));
            }
        }
        std::sort(reports.begin(), reports.end(), [](const Json& first, const Json& second) {
            if (first.at("submitted_at") == second.at("submitted_at")) {
                return first.at("submission_id") < second.at("submission_id");
            }
            return first.at("submitted_at") > second.at("submitted_at");
        });
        reply(response, 200, {
            {"assignment_id", assignment}, {"total", reports.size()}, {"passed", passed},
            {"failed", reports.size() - passed}, {"reports", reports}
        });
    });

    return serve(server, "Analyze", "8082", 16 * 1024);
}
