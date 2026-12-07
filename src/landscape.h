#pragma once

#include "environment_settings.h"

#include <array>
#include <memory>
#include <vector>

struct Terrain {
    static constexpr int resolution = 129;
    static constexpr float halfSize = 128.0f;
    static constexpr float step = 2.0f;
    static constexpr float walkLimit = halfSize - step;
    static constexpr float shoreLimit = -0.08f;

    explicit Terrain(const EnvironmentShape& shape = {});
    float Height(float x, float z) const;
    std::array<float, resolution * resolution> heights{};
};

#if defined(CGAME_DEV_UI)
bool CheckCrownExposure();
#endif

struct AudioHabitat;

class Landscape {
public:
    explicit Landscape(const Terrain& terrain, const EnvironmentSettings& settings = {});
    void SetLook(const EnvironmentLook& look);
    bool RebuildGeometry(const Terrain& terrain,const EnvironmentSettings& settings);
    ~Landscape();
    Landscape(const Landscape&) = delete;
    Landscape& operator=(const Landscape&) = delete;

    bool Ready() const;
    AudioHabitat SoundHabitat(const Terrain& terrain,float x,float z) const;
    float FocalLength() const { return look.focalLength; }
    // Called before BeginDrawing; the reflection uses its own framebuffer.
    void RenderReflection(Camera3D camera) const;
    void Draw(Camera3D camera, int width = 0, int height = 0) const;
    Vector3 DirectionToSun() const { return sunDirection; }
    bool SetReflectionHeadroom(bool enabled);
    void SetMassifYaw(float clockwiseDegrees);
    void SetForestFlicker(const Terrain& terrain, const EnvironmentShape& shape, int seed);
    void ClearForestFlicker();

private:
    void DrawSky(Camera3D camera, int width, int height) const;
    void DrawScenery(Camera3D camera, bool includeGrass) const;

    struct FlickerForest;
    std::unique_ptr<FlickerForest> flickerForest;
    Matrix massifTransform{};
    float massifYaw = 0;
    EnvironmentLook look;
    bool uniformsReady = true;
    int sceneryHaze{-1}, cutoutTint{-1}, basinRadii{-1};
    struct SceneGeometry;
    std::unique_ptr<SceneGeometry> geometry;
    Material scenery{}, ground{}, lake{}, bark{}, stones{};
    Shader sky{}, cutout{};
    std::array<Material, 3> vegetation{};
    Texture2D plume{};
    Texture2D externalMassif{}, externalWest{}, snowMask{}, ridgeMask{}, cirrus{};
    int ridgeBiasLoc{-1};
    Vector4 importedTone{};
    Vector3 importedShade{}, importedStone{}, importedHighlight{};
    int sceneryTone{-1}, sceneryShade{-1}, sceneryStone{-1}, sceneryHighlight{-1};
    int snowControlsLoc{-1}, massifRockLoc{-1}, snowHighlightLoc{-1}, snowShadeLoc{-1};
    Vector3 newSnowHighlight{}, newSnowShade{};
    float snowBias{}, snowRetention{};
    std::vector<unsigned short> terrainHero, terrainWest;
    int sceneryBake{-1};
    RenderTexture2D reflection{};
    RenderTexture2D extendedReflection{};
    int framebufferSize = -1;
    int sceneryHeadroom = -1;
    bool reflectionHeadroom = false;
    Vector3 sunDirection{};
    int skyForward{-1}, skyRight{-1}, skyUp{-1}, skySun{-1};
    int stoneEye{-1}, stoneClip{-1}, grassDraw{-1};
    int sceneryEye{-1}, groundEye{-1}, waterEye{-1}, cutoutEye{-1}, barkEye{-1}, reflectedGround{-1};
};
