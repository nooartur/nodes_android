#pragma once

#include <string>
#include <cstdint>

struct Artifact {

    std::string hash;
    std::string name;
    std::string local_path;

    uint64_t size = 0;

    std::string platform;
    std::string architecture;

    uint64_t timestamp = 0;
    std::string source_node_id;
};

std::vector<Artifact> load_artifacts();

// void save_artifact(const Artifact& a);

  //  std::string hash;

  //  std::string name;

 //   uint64_t size = 0;

  //  std::string platform;
   // std::string architecture;

   // uint64_t timestamp = 0;

 //   std::string local_path;
//};