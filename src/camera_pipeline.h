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
                   bool displayP3, int frame, float dt = 0, bool suppressAdaptation = false,
                   bool allowShutter = false, float shutterDt = 0, bool suppressCodec = false);
    void Present() const;
    const char* CodecStatus() const { return codecStatus; }
    int CodecWidth() const { return codecActive ? finished.texture.width : 0; }
    int CodecHeight() const { return codecActive ? finished.texture.height : 0; }
    void ResetShutter() { previousValid = false; }
    bool ShutterActive() const { return shutterScale > 0; }
    Vector3 ShutterPreviousForward() const { return shutterPreviousForward; }
    Vector3 ShutterPreviousUp() const { return shutterPreviousUp; }
    float ShutterPreviousInterval() const { return shutterPreviousInterval; }
    void ResetAdaptation() { meterValid = false; ResetFocus(); }
    void ResetFocus() { focusValid = false; }
#if defined(CGAME_DEV_UI)
    Vector4 ReadCameraHistory() const;
    Vector2 ReadAdaptation() const;
    static bool CheckAdaptationMeter();
    static bool CheckFocusMotor();
    static bool CheckShutter();
    static bool CheckCompression();
    Vector2 ReadFocus() const;
#endif
    void RequestLutReload() { reloadLut = true; }
    const char* EffectiveFormat() const;
    const char* FocusStatus() const { return focusStatus; }
    const char* OpticalStatus() const { return opticalStatus; }
    const std::string& EffectiveLut() const { return effectiveLut; }
    const std::string& LutHash() const { return lutHash; }
    int SceneWidth() const { return active ? scene.texture.width : 0; }
    int SceneHeight() const { return active ? scene.texture.height : 0; }

private:
    void DrawComposite(float width,float height) const;
    bool PrepareCodec(int width,int height);
    void DrawCodec(Texture2D source,float width,float height) const;
    RenderTexture2D finished{};
    Shader codec{};
    int codecParams = -1, codecGrid = -1, codecMaster = -1;
    int codecWidthAttempted = 0, codecHeightAttempted = 0;
    bool codecAttempted = false, codecActive = false;
    const char* codecStatus = "off";
    void UpdateAdaptation(const EnvironmentLook& look, Vector3 sun, float dt, bool exposurePass = true, bool focusPass = false);
    RenderTexture2D history[2]{};
    Shader meter{};
    int meterUniforms[9]{};
    int historyIndex = 0;
    bool meterAttempted = false;
    bool focusValid = false, focusActive = false, focusBlur = false;
    const char* focusStatus = "off";
    Vector2 clipInverse{};
    bool meterValid = false, meterActive = false;
    RenderTexture2D scene{};
    Shader composite{}, baseComposite{}, motionComposite{};
    static Shader LoadComposite(int* locations,bool shutter);
    RenderTexture2D shafts{};
    Shader scatter{};
    Vector4 projectedSun{};
    const char* opticalStatus = "off";
    float opticalSunFade = 0;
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
    int baseUniforms[21]{}, motionUniforms[23]{};
    int* uniforms = baseUniforms;
    bool motionShaderAttempted = false;
    bool reloadLut = false;
    int previousFilter = -1;
    bool previousValid = false;
    Camera3D previousCamera{};
    float shutterScale = 0, shutterPreviousInterval = 0;
    Vector3 shutterPreviousForward{}, shutterPreviousUp{};
};
