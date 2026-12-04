#pragma once

#include <raylib.h>
#include <string>
#include <string_view>

class Landscape;
struct EnvironmentLook;

RenderTexture2D LoadCameraTarget(int width, int height, bool halfFloat, bool sampleDepth = false);

enum class CameraLookMode { Raw, Identity, Daylight, Digital, Film, Hybrid };

#if defined(CGAME_DEV_UI)
bool CheckCameraHeadroom();
#endif
bool ValidCameraLutName(std::string_view name);
void SelectCameraLook(EnvironmentLook& look, CameraLookMode mode);

struct CameraSettings {
    CameraLookMode mode = CameraLookMode::Raw;
    int width = 960;
    bool halfFloat = false;
    bool point = false;
    float exposure = 0.0f;
    bool clipping = false;
};

class CameraPipeline {
public:
    CameraPipeline() = default;
    ~CameraPipeline();
    CameraPipeline(const CameraPipeline&) = delete;
    CameraPipeline& operator=(const CameraPipeline&) = delete;

    void DrawWorld(Landscape& landscape, Camera3D camera, const CameraSettings& settings, const EnvironmentLook& look,
                   bool displayP3, int frame, float dt = 0, bool suppressAdaptation = false);
    void Present() const;
    void ResetAdaptation() { meterValid = false; }
#if defined(CGAME_DEV_UI)
    Vector2 ReadAdaptation() const;
    static bool CheckAdaptationMeter();
#endif
    void RequestLutReload() { reloadLut = true; }
    const char* EffectiveFormat() const;
    const std::string& EffectiveLut() const { return effectiveLut; }
    const std::string& LutHash() const { return lutHash; }
    int SceneWidth() const { return active ? scene.texture.width : 0; }
    int SceneHeight() const { return active ? scene.texture.height : 0; }

private:
    void UpdateAdaptation(const EnvironmentLook& look, Vector3 sun, float dt);
    RenderTexture2D history[2]{};
    Shader meter{};
    int meterUniforms[6]{};
    int historyIndex = 0;
    bool meterAttempted = false;
    bool meterValid = false, meterActive = false;
    RenderTexture2D scene{};
    Shader composite{};
    RenderTexture2D shafts{};
    Shader scatter{};
    Vector4 projectedSun{};
    bool requestedDepth = false;
    bool effectiveDepth = false;
    bool shaftAttempted = false;
    bool shaftsVisible = false;
    int scatterSun = -1;
    int scatterSettings = -1;
    bool active = false;
    bool requestedHalfFloat = false;
    bool effectiveHalfFloat = false;
    int requestedWidth = 0;
    bool shaderAttempted = false;
    void UpdateLut(std::string_view name);
    Texture2D lut{};
    int lutSize = 0;
    std::string requestedLut = "none";
    std::string effectiveLut = "none";
    std::string lutHash;
    int uniforms[16]{};
    bool reloadLut = false;
    int previousFilter = -1;
};
