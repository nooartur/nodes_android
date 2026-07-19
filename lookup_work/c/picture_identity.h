#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

struct PictureIdentityArtifact
{
    bool success = false;
    std::string node_id;
    uint64_t log_bytes = 0;
    int point_count = 0;
    std::filesystem::path large_path;
    std::filesystem::path preview_path;
    std::string error;
};

PictureIdentityArtifact ensure_picture_identity(
    const std::string& node_id,
    uint64_t log_bytes,
    bool simulated,
    bool force);

uint64_t picture_identity_log_bytes(const std::string& node_id);


