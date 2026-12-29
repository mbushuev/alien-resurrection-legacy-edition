#pragma once
#include "facility_host.h"
#include "native_scene.h"

namespace reborn {
struct GameMesh {
    std::vector<HwVertex> vertices;
    Stage6VertUniform vertex{};
    Stage6FragUniform fragment{};
    Stage6GpuLight lights[STAGE6_MAX_LIGHTS]{};
    void prepare(const Scene& scene,const Mesh& fixed,const Mesh& moving,float aspect);
};
}
