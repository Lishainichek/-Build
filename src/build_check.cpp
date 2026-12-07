#include "build_check.hpp"

#include <archive.h>
#include <archive_entry.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <memory>

namespace {

constexpr std::size_t MaxZipEntries = 250;
constexpr std::size_t MaxUnpackedSize = 24 * 1024 * 1024;

std::string extension(std::string_view filename) {
    auto result = std::filesystem::path(filename).extension().string();
    for (auto& ch : result) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return result;
}

bool isCpp(const std::string& ext) {
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx";
}

bool identifierChar(unsigned char ch) {
    return std::isalnum(ch) || ch == '_';
}

std::string_view nextToken(std::string_view source, std::size_t& pos) {
    while (pos < source.size()) {
        if (std::isspace(static_cast<unsigned char>(source[pos]))) {
            ++pos;
        } else if (source.substr(pos, 2) == "//") {
            pos = std::min(source.find('\n', pos + 2), source.size());
        } else if (source.substr(pos, 2) == "/*") {
            const auto end = source.find("*/", pos + 2);
            pos = end == source.npos ? source.size() : end + 2;
        } else {
            break;
        }
    }

    if (pos == source.size()) {
        return {};
    }
    const auto start = pos++;
    const char first = source[start];
    if (identifierChar(first)) {
        while (pos < source.size() && identifierChar(source[pos])) {
            ++pos;
        }
    } else if (first == '"' || first == '\'') {
        while (pos < source.size()) {
            const char ch = source[pos++];
            if (ch == first) {
                break;
            }
            if (ch == '\\' && pos < source.size()) {
                ++pos;
            }
        }
    }
    return source.substr(start, pos - start);
}

bool hasMain(std::string_view source) {
    bool afterMain = false;
    bool afterParameters = false;
    std::size_t parens = 0;
    std::size_t pos = 0;
    while (pos < source.size()) {
        const auto token = nextToken(source, pos);
        if (parens > 0) {
            if (token == "(") {
                ++parens;
            } else if (token == ")") {
                afterParameters = (--parens == 0);
            }
            continue;
        }
        if (afterParameters && token == "{") {
            return true;
        }
        if (afterMain && token == "(") {
            parens = 1;
        }
        afterParameters = false;
        afterMain = (token == "main");
    }
    return false;
}

BuildCheck checkZip(std::string_view contents) {
    const BuildCheck badZip = {false, {"ZIP не читается. Проверьте, что архив целый и без пароля."}};
    const BuildCheck largeZip = {false, {"Лимит ZIP — 250 записей и 24 МиБ после распаковки."}};
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(
        archive_read_new(), &archive_read_free);
    if (!reader) {
        return badZip;
    }
    if (archive_read_support_format_zip_seekable(reader.get()) != ARCHIVE_OK ||
        archive_read_open_memory(reader.get(), contents.data(), contents.size()) != ARCHIVE_OK) {
        return badZip;
    }

    std::size_t entries = 0;
    std::size_t unpackedSize = 0;
    std::size_t cppCount = 0;
    bool mainFound = false;
    std::array<char, 8192> buffer;
    archive_entry* entry = nullptr;

    int status;
    while ((status = archive_read_next_header(reader.get(), &entry)) == ARCHIVE_OK) {
        if (++entries > MaxZipEntries) {
            return largeZip;
        }
        if (archive_entry_filetype(entry) != AE_IFREG) {
            continue;
        }
        if (archive_entry_size(entry) > static_cast<la_int64_t>(MaxUnpackedSize - unpackedSize)) {
            return largeZip;
        }

        const char* name = archive_entry_pathname(entry);
        const bool cpp = name && isCpp(extension(name));
        if (cpp) {
            ++cppCount;
        }
        std::string source;
        for (;;) {
            const auto bytes = archive_read_data(reader.get(), buffer.data(), buffer.size());
            if (bytes < 0) {
                return badZip;
            }
            if (bytes == 0) {
                break;
            }
            unpackedSize += static_cast<std::size_t>(bytes);
            if (unpackedSize > MaxUnpackedSize) {
                return largeZip;
            }
            if (cpp && !mainFound) {
                source.append(buffer.data(), static_cast<std::size_t>(bytes));
            }
        }
        if (cpp && !mainFound) {
            mainFound = hasMain(source);
        }
    }
    if (status != ARCHIVE_EOF) {
        return badZip;
    }

    BuildCheck result{mainFound, {"ZIP прочитан. Файлов с расширением C++: " + std::to_string(cppCount)}};
    result.details.push_back(mainFound ? "В одном из файлов найдена функция main."
                                       : "В исходниках не найдена функция main.");
    return result;
}

}

BuildCheck checkBuild(std::string_view filename, std::string_view contents) {
    if (contents.empty()) {
        return {false, {"Файл пустой."}};
    }
    const auto ext = extension(filename);
    if (ext == ".zip") {
        return checkZip(contents);
    }
    if (!isCpp(ext)) {
        return {false, {"Поддерживаются .cpp, .cc, .cxx и .zip."}};
    }

    const bool mainFound = hasMain(contents);
    return {mainFound, {mainFound ? "В исходнике найдена функция main."
                                 : "В исходнике не найдена функция main."}};
}
