#pragma once

#include <vector>
#include <fstream>
#include <sstream>
#include <string>

#include "artifact.h"

#include <filesystem>

#ifndef _WIN32
#include <unistd.h>
#endif

// =========================================================
// load_artifacts
//
// Загружает append-only artifact catalog.
//
// Формат:
//
// hash name size platform arch timestamp source_node_id local_path
//
// =========================================================
inline std::vector<Artifact> load_artifacts() {

    std::vector<Artifact> list;

    std::ifstream in("artifacts.dat");

    if (!in.good()) {

        std::ofstream out("artifacts.dat");

        return list;
    }

    std::string line;

    while (std::getline(in, line)) {

        if (line.empty())
            continue;

        std::stringstream ss(line);

        Artifact a;

        ss
            >> a.hash
            >> a.name
            >> a.size
            >> a.platform
            >> a.architecture
            >> a.timestamp
            >> a.source_node_id;

        std::getline(ss, a.local_path);

        if (!a.local_path.empty() &&
            a.local_path[0] == ' ')
        {
            a.local_path.erase(0, 1);
        }

        if (!a.hash.empty()) {

            list.push_back(a);
        }
    }

    return list;
}

// =========================================================
// has_artifact
//
// Проверка наличия artifact в artifacts.dat
// =========================================================
inline bool has_artifact(const std::string& hash) {

    auto list = load_artifacts();

    for (auto& a : list) {

        if (a.hash == hash)
            return true;
    }

    return false;
}

// =========================================================
// museum_has
//
// Проверка наличия binary artifact в museum/
// =========================================================
inline bool museum_has(const std::string& hash) {

    std::ifstream in(
        (std::filesystem::path("museum") / hash).string(),
        std::ios::binary);

    return in.good();
}

// =========================================================
// save_artifact
//
// APPEND-ONLY artifact storage.
//
// ВАЖНО:
// - никогда не переписывает artifacts.dat
// - никогда не заменяет старые записи
// - только append
//
// Защита:
// - duplicate hash не добавляется повторно
//
// =========================================================
inline void save_artifact(const Artifact& a) {

    // Проверка существования такого artifact

    std::ifstream check("artifacts.dat");

    std::string line;

    while (std::getline(check, line)) {

        std::stringstream ss(line);

        Artifact old;

        ss
            >> old.hash
            >> old.name
            >> old.size
            >> old.platform
            >> old.architecture
            >> old.timestamp
            >> old.source_node_id;

        if (old.hash == a.hash) {

            // уже существует
            return;
        }
    }

    check.close();

    // Только append

    std::ofstream out(
        "artifacts.dat",
        std::ios::app);

    out
        << a.hash << " "
        << a.name << " "
        << a.size << " "
        << a.platform << " "
        << a.architecture << " "
        << a.timestamp << " "
        << a.source_node_id << " "
        << a.local_path
        << "\n";
}