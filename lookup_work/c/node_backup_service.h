#pragma once

#include <filesystem>
#include <string>

struct NodeBackupOperationResult {
    bool success = false;
    std::string message;
    std::string node_id;
};

class NodeBackupService {
public:
    static NodeBackupOperationResult create(const std::filesystem::path& archive);
    static NodeBackupOperationResult restore(const std::filesystem::path& archive);
};
