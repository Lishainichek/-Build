#pragma once

#include <string>
#include <string_view>
#include <vector>

struct BuildCheck {
    bool success;
    std::vector<std::string> details;
};

BuildCheck checkBuild(std::string_view filename, std::string_view contents);
