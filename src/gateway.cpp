#include "common.hpp"

#include <ctime>

std::string currentTime() {
    const auto now = std::time(nullptr);
    std::tm utc{};
    gmtime_r(&now, &utc);
    char value[32];
    std::strftime(value, sizeof(value), "%Y-%m-%dT%H:%M:%SZ", &utc);
    return value;
}

void serviceError(httplib::Response& response, int status, const char* service,
                  const std::string& artifactId = {}) {
    Json data = {{"service", service}};
    if (status == 503) {
        data["error"] = "service_unavailable";
        data["message"] = std::string("Сервис ") + service + " недоступен или не ответил вовремя.";
    } else {
        data["error"] = "bad_service_response";
        data["message"] = std::string("Сервис ") + service + " вернул неожиданный ответ.";
    }
    if (!artifactId.empty()) {
        data["artifact_id"] = artifactId;
    }
    reply(response, status, data);
}

void relay(httplib::Response& response, const httplib::Result& result,
           const char* service, int expectedStatus, const std::string& artifactId = {}) {
    if (!result) {
        serviceError(response, 503, service, artifactId);
        return;
    }
    auto data = Json::parse(result->body, nullptr, false);
    const bool isError = result->status >= 400 && result->status < 600;
    if (!data.is_object() || (result->status != expectedStatus && !isError)) {
        serviceError(response, 502, service, artifactId);
        return;
    }
    if (isError) {
        if (!data.contains("service")) {
            data["service"] = service;
        }
        if (!artifactId.empty()) {
            data["artifact_id"] = artifactId;
        }
    }
    reply(response, result->status, data);
}

int main() {
    const auto storeUrl = env("STORE_URL", "http://127.0.0.1:8081");
    const auto analyzeUrl = env("ANALYZE_URL", "http://127.0.0.1:8082");
    const auto page = readFile(fs::path(env("WEB_DIR", "web")) / "index.html");

    httplib::Server server;
    server.Get("/", [&](const httplib::Request&, httplib::Response& response) {
        response.set_content(page, "text/html; charset=utf-8");
    });

    server.Post("/submissions", [&](const httplib::Request& request, httplib::Response& response) {
        if (!request.is_multipart_form_data()) {
            error(response, 415, "invalid_content_type", "Отправьте данные как multipart/form-data.");
            return;
        }
        if (request.form.get_field_count("student") != 1 ||
            request.form.get_field_count("assignment_id") != 1 ||
            request.form.get_file_count("file") != 1) {
            error(response, 400, "invalid_submission", "Нужны поля student, assignment_id и один файл file.");
            return;
        }

        const auto student = trim(request.form.get_field("student"));
        const auto assignment = trim(request.form.get_field("assignment_id"));
        const auto file = request.form.get_file("file");
        const auto slash = file.filename.find_last_of("/\\");
        const auto filename = slash == std::string::npos ? file.filename : file.filename.substr(slash + 1);
        if (!validText(student, 160) || !validText(filename, 255) || !validAssignment(assignment)) {
            error(response, 400, "invalid_submission", "Проверьте имя студента, имя файла и ID задания.");
            return;
        }
        if (file.content.size() > MaxFileSize) {
            error(response, 413, "file_too_large", "Лимит файла — 10 МиБ.");
            return;
        }
        const auto submittedAt = currentTime();

        httplib::Client store(storeUrl);
        setTimeouts(store, 5);
        const auto stored = store.Post("/artifacts", file.content, "application/octet-stream");
        if (!stored || stored->status >= 400) {
            relay(response, stored, "store", 201);
            return;
        }
        const auto artifact = Json::parse(stored->body, nullptr, false);
        if (stored->status != 201 || !artifact.is_object() || !artifact.contains("artifact_id") ||
            !artifact["artifact_id"].is_string() ||
            !validId(artifact["artifact_id"].get_ref<const std::string&>())) {
            serviceError(response, 502, "store");
            return;
        }

        const auto artifactId = artifact["artifact_id"].get<std::string>();
        const Json metadata = {
            {"artifact_id", artifactId}, {"student", student}, {"assignment_id", assignment},
            {"submitted_at", submittedAt}, {"filename", filename}
        };
        httplib::Client analyze(analyzeUrl);
        setTimeouts(analyze, 12);
        const auto analyzed = analyze.Post("/reports", metadata.dump(), JsonType);
        relay(response, analyzed, "analyze", 201, artifactId);
    });

    httplib::Server::Handler getReport = [&](const httplib::Request& request,
                                             httplib::Response& response) {
        httplib::Client analyze(analyzeUrl);
        setTimeouts(analyze, 5);
        const auto result = analyze.Get(request.path);
        relay(response, result, "analyze", 200);
    };
    server.Get(R"(/reports/([0-9a-f]{32}))", getReport);
    server.Get(R"(/assignments/([A-Za-z0-9_-]{1,64})/reports)", getReport);

    return serve(server, "Gateway", "8080", MaxFileSize + 64 * 1024);
}
