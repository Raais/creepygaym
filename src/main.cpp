#include "landscape.h"
#include "camera_pipeline.h"
#include "environment_audio.h"

#include <raylib.h>
#include <raymath.h>
#include <rlgl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <numbers>
#include <vector>
#include <memory>

#if defined(CGAME_DEV_UI)
#include "dev/environment_inspector.h"

#if defined(__APPLE__)
#include <mach/mach.h>
#endif
#endif

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#endif

namespace {

constexpr int kWindowWidth = 960;
constexpr int kWindowHeight = 540;
constexpr int kTargetFps = 30;
constexpr float kWalkSpeed = 1.4f;
constexpr float kSprintSpeed = 2.8f;
constexpr double kRadiansPerDegree = std::numbers::pi/180.0;
constexpr Vector3 kSpawnEye{-50.5088921f,5.37101364f,73.5673676f};
constexpr float kEyeHeight = 1.7f;
float LensVerticalFov(float focalLength, float aspect) {
    const float sensorHeight = 36.0f/aspect;
    return 2*std::atan(sensorHeight/(2*focalLength))*RAD2DEG;
}
constexpr float kMouseSensitivity = 0.0025f; // radians per mouse displacement unit
constexpr float kPitchLimit = 89.0f * DEG2RAD;
constexpr double kMaxInputInterval = 0.1; // discard stale input after stalls

struct Player {
    Vector3 feet{-12.0f, 0.0f, 40.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
};

enum class View { Spawn, Shore, Overview, Trees, Hillside, Rear, Valley, Bank, FarBank, Floor, Sun, Solar, Focus };

struct Options {
    CameraSettings camera;
    bool overrideCamera = false;
    bool overrideWidth = false;
    bool overrideExposure = false;
    int frameLimit = 0;                  // 0 = run until the window is closed
    bool checkMovement = false;
    bool reducedMotion = false;
    bool uncapped = false;
#if defined(CGAME_DEV_UI)
    const char* preset = nullptr;
    bool checkInspector = false;
    bool checkAdaptation = false;
    bool checkFocus = false;
    bool checkMotion = false;
    bool checkCompression = false;
    bool checkAudio = false;
    bool audioSmoke = false;
    int motionReplay = 0; // yaw, pitch, roll, still
    bool reference = false;
    bool animateMassif = false;
    int inspectorView = -1;
#endif
    View view = View::Spawn;
    const char* screenshotPath = nullptr; // taken on the last frame of a --frames run
};

struct HandheldPose {
    Vector3 previousFeet{};
    float time = 0, walking = 0;
    bool valid = false;
};

struct App {
    Options options;
    std::optional<CameraPipeline> cameraPipeline;
    EnvironmentAudio audio;
    AudioHabitat audioHabitat{};
    bool displayP3 = false;
    EnvironmentSettings startupSettings;
    int lookCycle = 0;
    Player player;
    std::optional<Player> flight;
    Terrain terrain;
    std::unique_ptr<Landscape> landscape;
#if defined(CGAME_DEV_UI)
    EnvironmentInspector inspector;
#endif
    double massifStartedAt = -1;
    float massifDegrees = 8;
    float massifSeconds = 5;
    int forestFlickerStep = -1;
    bool initialMotionConsumed = false;
    bool showOverlay = false;
    bool captured = false;
    HandheldPose handheld;
#if defined(__EMSCRIPTEN__)
    bool adaptationSuspended = false;
    double lastInputTime = 0.0;
    double nextDrawTime = 0.0;
    double lastDrawTime = 0.0;
#else
    bool discardNextMouseDelta = false;
#endif
    int frame = 0;
    bool done = false;
    double frameIntervalSum = 0.0; // seconds between frame starts (includes cap wait)
    double frameIntervalMax = 0.0;
    std::vector<double> benchmarkIntervals;
    double cpuTimeSum = 0.0;       // seconds, update + draw submission before EndDrawing()
};

#if !defined(CGAME_PUBLIC_BUILD)
CameraLookMode ParseCameraLookMode(const char* mode) {
    if (std::strcmp(mode,"identity") == 0) return CameraLookMode::Identity;
    if (std::strcmp(mode,"daylight") == 0) return CameraLookMode::Daylight;
    if (std::strcmp(mode,"digital") == 0) return CameraLookMode::Digital;
    if (std::strcmp(mode,"film") == 0) return CameraLookMode::Film;
    if (std::strcmp(mode,"hybrid") == 0) return CameraLookMode::Hybrid;
    return CameraLookMode::Raw;
}

#endif

CameraSettings CameraFor(const EnvironmentLook& look) {
    constexpr int widths[]{960,800,640,480};
    return {static_cast<CameraLookMode>(look.cameraMode),widths[look.cameraResolution],
            look.cameraHeadroom != 0,look.cameraPoint != 0,look.cameraExposure};
}

#if !defined(CGAME_PUBLIC_BUILD)
Options ParseOptions(int argc, char** argv) {
    Options options;
    const auto usage = [] {
        std::fputs("Camera: --look raw|identity|daylight|digital|film|hybrid, --scene-width 960|800|640|480, "
                   "--headroom, --point, --exposure EV\n",stderr);
        std::fprintf(stderr, "usage: cgame [--frames N] [--screenshot PATH.png] [--view spawn|shore|overview|trees|hillside|rear|valley|bank|farbank|floor|sun|solar|focus] [--check-movement] [--reduced-motion] [--uncapped (bounded)]\n");
#if defined(CGAME_DEV_UI)
        std::fputs("Developer options: --preset FILE.env, --check-inspector, --check-adaptation, --check-focus, --check-motion, --check-compression, --check-audio, --audio-smoke (bounded), --motion-replay yaw|pitch|roll|still (bounded), "
                   "--inspector-view camera|optics|focus|motion|compression|audio, --inspector-view massif|forest|sky (bounded), --capture-reference (bounded), --animate-massif\n",stderr);
#endif
        std::exit(2);
    };
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--look") == 0 && i+1 < argc) {
            const char* mode = argv[++i];
            options.camera.mode = ParseCameraLookMode(mode);
            options.overrideCamera = true;
            if (options.camera.mode == CameraLookMode::Raw && std::strcmp(mode,"raw") != 0) usage();
        } else if (std::strcmp(argv[i], "--scene-width") == 0 && i+1 < argc) {
            const int width = std::atoi(argv[++i]);
            if (width != 960 && width != 800 && width != 640 && width != 480) usage();
            options.camera.width = width;
            options.overrideWidth = true;
        } else if (std::strcmp(argv[i], "--headroom") == 0) {
            options.camera.halfFloat = true;
        } else if (std::strcmp(argv[i], "--point") == 0) {
            options.camera.point = true;
        } else if (std::strcmp(argv[i], "--exposure") == 0 && i+1 < argc) {
            char* end = nullptr;
            const char* start = argv[++i];
            const float ev = std::strtof(start,&end);
            if (end == start || *end || !std::isfinite(ev) || ev < -4 || ev > 4) usage();
            options.camera.exposure = ev;
            options.overrideExposure = true;
        } else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            options.frameLimit = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            options.screenshotPath = argv[++i];
        } else if (std::strcmp(argv[i], "--uncapped") == 0) {
            options.uncapped = true;
        } else if (std::strcmp(argv[i], "--reduced-motion") == 0) {
            options.reducedMotion = true;
        } else if (std::strcmp(argv[i], "--check-movement") == 0) {
            options.checkMovement = true;
#if defined(CGAME_DEV_UI)
        } else if (std::strcmp(argv[i], "--preset") == 0 && i+1 < argc) {
            options.preset = argv[++i];
        } else if (std::strcmp(argv[i], "--audio-smoke") == 0) {
            options.audioSmoke = true;
        } else if (std::strcmp(argv[i], "--check-audio") == 0) {
            options.checkAudio = true;
        } else if (std::strcmp(argv[i], "--check-compression") == 0) {
            options.checkCompression = true;
        } else if (std::strcmp(argv[i], "--check-motion") == 0) {
            options.checkMotion = true;
        } else if (std::strcmp(argv[i], "--motion-replay") == 0 && i+1 < argc) {
            const std::string_view mode = argv[++i];
            if (mode == "yaw") options.motionReplay = 1;
            else if (mode == "pitch") options.motionReplay = 2;
            else if (mode == "roll") options.motionReplay = 3;
            else if (mode == "still") options.motionReplay = 4;
            else usage();
        } else if (std::strcmp(argv[i], "--check-focus") == 0) {
            options.checkFocus = true;
        } else if (std::strcmp(argv[i], "--check-adaptation") == 0) {
            options.checkAdaptation = true;
        } else if (std::strcmp(argv[i], "--check-inspector") == 0) {
            options.checkInspector = true;
        } else if (std::strcmp(argv[i], "--animate-massif") == 0) {
            options.animateMassif = true;
        } else if (std::strcmp(argv[i], "--capture-reference") == 0) {
            options.reference = true;
        } else if (std::strcmp(argv[i], "--inspector-view") == 0 && i+1 < argc) {
            const char* category = argv[++i];
            if (std::strcmp(category,"massif") == 0) options.inspectorView = 1;
            else if (std::strcmp(category,"forest") == 0) options.inspectorView = 3;
            else if (std::strcmp(category,"sky") == 0) options.inspectorView = 6;
            else if (std::strcmp(category,"camera") == 0) options.inspectorView = 10;
            else if (std::strcmp(category,"optics") == 0) options.inspectorView = 12;
            else if (std::strcmp(category,"focus") == 0) options.inspectorView = 14;
            else if (std::strcmp(category,"motion") == 0) options.inspectorView = 15;
            else if (std::strcmp(category,"compression") == 0) options.inspectorView = 16;
            else if (std::strcmp(category,"audio") == 0) options.inspectorView = 17;
            else usage();
#endif
        } else if (std::strcmp(argv[i], "--view") == 0 && i + 1 < argc) {
            const char* view = argv[++i];
            if (std::strcmp(view, "shore") == 0) options.view = View::Shore;
            else if (std::strcmp(view, "overview") == 0) options.view = View::Overview;
            else if (std::strcmp(view, "trees") == 0) options.view = View::Trees;
            else if (std::strcmp(view, "hillside") == 0) options.view = View::Hillside;
            else if (std::strcmp(view, "rear") == 0) options.view = View::Rear;
            else if (std::strcmp(view, "valley") == 0) options.view = View::Valley;
            else if (std::strcmp(view, "bank") == 0) options.view = View::Bank;
            else if (std::strcmp(view, "farbank") == 0) options.view = View::FarBank;
            else if (std::strcmp(view, "floor") == 0) options.view = View::Floor;
            else if (std::strcmp(view, "sun") == 0) options.view = View::Sun;
            else if (std::strcmp(view, "solar") == 0) options.view = View::Solar;
            else if (std::strcmp(view, "focus") == 0) options.view = View::Focus;
            else if (std::strcmp(view, "spawn") != 0) usage();
        } else {
            usage();
        }
    }
    bool boundedView = options.view != View::Spawn;
#if defined(CGAME_DEV_UI)
    boundedView = boundedView && options.view != View::Solar && options.view != View::Focus && options.view != View::Shore;
#endif
    if ((boundedView || options.uncapped) && options.frameLimit <= 0) usage();
#if defined(CGAME_DEV_UI)
    if ((options.reference || options.motionReplay || options.audioSmoke || (options.inspectorView >= 0 && options.inspectorView != 10 && options.inspectorView != 12 && options.inspectorView != 14 && options.inspectorView != 15 && options.inspectorView != 16 && options.inspectorView != 17)) &&
        options.frameLimit <= 0) usage();
#endif
    return options;
}

const char* BackendName() {
    switch (rlGetVersion()) {
        case RL_OPENGL_33: return "OpenGL 3.3";
        case RL_OPENGL_43: return "OpenGL 4.3";
        case RL_OPENGL_ES_20: return "OpenGL ES 2.0 / WebGL 1";
        case RL_OPENGL_ES_30: return "OpenGL ES 3.0 / WebGL 2";
        default: return "other";
    }
}

#endif

void Look(Player& player, Vector2 mouse) {
    player.yaw = std::remainder(player.yaw + mouse.x * kMouseSensitivity, 2.0f * PI);
    player.pitch = Clamp(player.pitch - mouse.y * kMouseSensitivity, -kPitchLimit, kPitchLimit);
}

void MovePlayer(const Terrain& terrain, Player& player, float side, float forward, Vector2 mouse, float dt, bool sprint = false) {
    if (dt <= 0.0f || dt > kMaxInputInterval) return;
    Look(player, mouse);

    const float length = std::sqrt(side * side + forward * forward);
    if (length == 0.0f) return; // Looking in place preserves the initial camera height.
    const float speed = sprint ? kSprintSpeed : kWalkSpeed;
    const float distance = speed * dt / std::max(1.0f, length);
    const float sinYaw = std::sin(player.yaw);
    const float cosYaw = std::cos(player.yaw);
    const float x = Clamp(player.feet.x + (cosYaw * side + sinYaw * forward) * distance,
                          -Terrain::walkLimit, Terrain::walkLimit);
    const float z = Clamp(player.feet.z + (sinYaw * side - cosYaw * forward) * distance,
                          -Terrain::walkLimit, Terrain::walkLimit);
    const float height = terrain.Height(x, z);
    if (height >= Terrain::shoreLimit) player.feet = {x, height, z};
}

Camera3D PlayerCamera(const Player& player,float fov = 60.0f) {
    const Vector3 eye = Vector3Add(player.feet, {0.0f, kEyeHeight, 0.0f});
    const float horizontal = std::cos(player.pitch);
    const Vector3 direction = {std::sin(player.yaw) * horizontal, std::sin(player.pitch),
                               -std::cos(player.yaw) * horizontal};
    return {eye, Vector3Add(eye, direction), {0.0f, 1.0f, 0.0f}, fov, CAMERA_PERSPECTIVE};
}

float MotionNoise(float t,unsigned seed) {
    const auto hash = [seed](unsigned i) {
        unsigned bits = i*747796405u + seed*2891336453u;
        bits = (bits ^ (bits >> 16u))*2246822519u;
        return float((bits ^ (bits >> 13u)) & 65535u)/32767.5f-1.0f;
    };
    const unsigned i = static_cast<unsigned>(t);
    const float f = t-float(i);
    return std::lerp(hash(i),hash(i+1),f*f*(3-2*f));
}

float HandheldNoise(float t,unsigned seed) {
    return 0.50f*MotionNoise(t*0.33f,seed)+0.35f*MotionNoise(t*1.17f,seed+7)+
           0.15f*MotionNoise(t*3.1f,seed+19);
}

Camera3D HandheldCamera(Camera3D base,const EnvironmentLook& look,HandheldPose& state,
                        Vector3 feet,float dt,bool active) {
    const bool enabled = look.cameraHandheld > 0 || look.cameraWalkSway > 0 || look.cameraHandheldRoll > 0;
    if (!active || !enabled || !(dt>0 && dt<=0.1f)) {
        state = {};
        return base;
    }
    if (!state.valid) {
        state.previousFeet = feet;
        state.valid = true;
        return base;
    }
    const float speed = std::hypot(feet.x-state.previousFeet.x,feet.z-state.previousFeet.z)/dt;
    state.previousFeet = feet;
    state.walking = std::lerp(state.walking,std::min(speed/1.4f,1.35f),1-std::exp(-dt/0.2f));
    state.time += dt;

    const float fade = std::min(state.time/0.25f,1.0f);
    const float amplitude = (look.cameraHandheld+look.cameraWalkSway*state.walking)*fade*DEG2RAD;
    const Vector3 forward = Vector3Normalize(Vector3Subtract(base.target,base.position));
    const Vector3 right = Vector3Normalize(Vector3CrossProduct(forward,base.up));
    const Vector3 up = Vector3CrossProduct(right,forward);
    Vector3 aimed = Vector3RotateByAxisAngle(forward,up,amplitude*HandheldNoise(state.time,11));
    const Vector3 pitchedRight = Vector3Normalize(Vector3CrossProduct(aimed,up));
    aimed = Vector3RotateByAxisAngle(aimed,pitchedRight,amplitude*HandheldNoise(state.time,37));
    const Vector3 renderUp = Vector3CrossProduct(pitchedRight,aimed);
    base.target = Vector3Add(base.position,aimed);
    base.up = Vector3RotateByAxisAngle(renderUp,aimed,
                 look.cameraHandheldRoll*fade*DEG2RAD*HandheldNoise(state.time,73));
    return base;
}

#if defined(CGAME_DEV_UI)
bool CheckHandheld() {
    const Camera3D base{{3,2,1},{3,2,0},{0,1,0},45,CAMERA_PERSPECTIVE};
    EnvironmentLook look;
    look.cameraHandheld = 0.65f;
    look.cameraWalkSway = 0.9f;
    look.cameraHandheldRoll = 0.5f;
    HandheldPose a,b;
    Camera3D slow = base,fast = base;
    HandheldCamera(base,look,a,{},1.0f/20,true);
    HandheldCamera(base,look,b,{},1.0f/60,true);
    for (int i=0;i<40;++i) slow = HandheldCamera(base,look,a,{},1.0f/20,true);
    for (int i=0;i<120;++i) fast = HandheldCamera(base,look,b,{},1.0f/60,true);
    bool ok = Vector3Distance(slow.target,fast.target)<0.00001f &&
              Vector3Distance(slow.up,fast.up)<0.00001f && Vector3Equals(slow.position,base.position);
    for (int i=1;i<=30;++i) HandheldCamera(base,look,a,{i*0.046667f,0,0},1.0f/30,true);
    ok = ok && a.walking>0.95f;
    for (int i=0;i<45;++i) HandheldCamera(base,look,a,{1.40001f,0,0},1.0f/30,true);
    ok = ok && a.walking<0.002f;
    const Camera3D reset = HandheldCamera(base,look,a,{},0.25f,true);
    return ok && !a.valid && Vector3Equals(reset.target,base.target) && Vector3Equals(reset.up,base.up);
}
#endif

Player StartingPlayer(const Terrain& terrain, View view) {
    Player player;
    if (view == View::Spawn) {
        player.feet = {kSpawnEye.x,
                       std::max(kSpawnEye.y-kEyeHeight,terrain.Height(kSpawnEye.x,kSpawnEye.z)),
                       kSpawnEye.z};
        player.yaw = static_cast<float>(32.6193169098*kRadiansPerDegree);
        player.pitch = static_cast<float>(22.2021190009*kRadiansPerDegree);
        return player;
    }
#if !defined(CGAME_PUBLIC_BUILD)
    if (view == View::Shore) {
        player.feet = {-11.0f, 0.0f, 13.0f};
        player.yaw = 6.0f * DEG2RAD;
    } else if (view == View::Trees) {
        player.feet = {-35.0f, 0.0f, 24.0f};
        player.yaw = 6.0f * DEG2RAD;
    } else if (view == View::Focus) {
        player.yaw = -23.0f*DEG2RAD;
        player.feet = {-35.0f+5.8f*std::sin(player.yaw),0,24.0f-5.8f*std::cos(player.yaw)};
        player.yaw -= 12.0f*DEG2RAD;
    } else if (view == View::Hillside) {
        player.feet = {52,0,24};
        player.yaw = -43.0f*DEG2RAD;
    } else if (view == View::Rear) {
        player.feet = {-12,0,40};
        player.yaw = 155.0f*DEG2RAD;
    } else if (view == View::Valley) {
        player.feet = {-55,0,48};
        player.yaw = 12.0f*DEG2RAD;
    } else if (view == View::Bank) {
        player.feet = {10,0,7};
        while (player.feet.z < 24 && terrain.Height(player.feet.x,player.feet.z) < 0.45f) player.feet.z += 0.5f;
        player.yaw = 14*DEG2RAD;
        player.pitch = -30*DEG2RAD;
    } else if (view == View::FarBank) {
        player.feet = {-14,0,-58};
        while (player.feet.z > -74 && terrain.Height(player.feet.x,player.feet.z) < 0.45f) player.feet.z -= 0.5f;
        player.yaw = 170*DEG2RAD;
        player.pitch = -34*DEG2RAD;
    } else if (view == View::Floor) {
        player.feet = {-38,0,16};
        player.yaw = -30*DEG2RAD;
        player.pitch = -24*DEG2RAD;
    } else if (view == View::Overview) {
        player.feet = {-34.0f, 95.0f, 106.0f};
        player.pitch = -17.5f * DEG2RAD;
        player.yaw = 12.0f * DEG2RAD;
        return player;
    }
    player.feet.y = terrain.Height(player.feet.x, player.feet.z);
#endif
    return player;
}

void MoveWithAudio(App& app,float side,float forward,Vector2 mouse,float dt,bool sprint) {
    const Vector3 before = app.player.feet;
    MovePlayer(app.terrain,app.player,side,forward,mouse,dt,sprint);
    if (app.audio.AdvanceFootsteps(before,app.player.feet,dt,sprint)) {
        const auto& foot = app.player.feet;
        app.audio.PlayFootstep(sprint,app.landscape->SoundHabitat(app.terrain,foot.x,foot.z));
    }
}

void UpdateAudio(App& app,float dt,bool audition) {
    const auto& feet = app.flight ? app.flight->feet : app.player.feet;
    if (app.captured || audition)
        app.audioHabitat = app.landscape->SoundHabitat(app.terrain,feet.x,feet.z);
    if (app.flight) app.audio.StopSteps();
    app.audio.Update(dt,app.captured,audition,app.audioHabitat);
}

#if defined(CGAME_DEV_UI)
bool CheckAudio(App& app) {
    bool ok = true;
    for (int rate : {20,30,60,0}) {
        for (bool sprint : {false,true}) {
            FootstepClock clock;
            Player p = StartingPlayer(app.terrain,View::Spawn);
            int count = 0;
            float elapsed = 0;
            for (int i=0;elapsed<3;++i) {
                const float dt = std::min(3-elapsed,rate ? 1.0f/rate : (i%2 ? 0.041f : 0.023f));
                const Vector3 before = p.feet;
                MovePlayer(app.terrain,p,0,0,{},dt,sprint);
                ok = ok && !clock.Advance(before,p.feet,dt,sprint);
                const float metres = (sprint ? kSprintSpeed : kWalkSpeed)*dt;
                count += clock.Advance({0,0,0},{0,0,metres},dt,sprint);
                elapsed += dt;
            }
            const bool teleport = clock.Advance({}, {4,0,0},0.03f,sprint);
            const bool stall = clock.Advance({}, {1,0,0},0.4f,sprint);
            ok = ok && count==(sprint ? 8 : 5) && !teleport && !stall;
            std::printf("AUDIO CHECK rate=%d sprint=%d steps=%d\n",rate,sprint,count);
        }
    }
    FootstepClock clock;
    Player p = StartingPlayer(app.terrain,View::Shore);
    int steps = 0, shore = 0;
    for (int i=0;i<480;++i) {
        const auto before = p.feet;
        MovePlayer(app.terrain,p,0,1,{},1.0f/30);
        if (clock.Advance(before,p.feet,1.0f/30,false)) {
            ++steps;
            shore += app.landscape->SoundHabitat(app.terrain,p.feet.x,p.feet.z).shore;
        }
    }
    const auto before = p.feet;
    for (int i=0;i<45;++i) {
        MovePlayer(app.terrain,p,0,1,{},1.0f/30);
        ok = ok && !clock.Advance(before,p.feet,1.0f/30,false);
    }
    std::printf("AUDIO CHECK shore route steps=%d gritty=%d\n",steps,shore);
    return ok && steps>0 && shore>0;
}
#endif

#if !defined(CGAME_PUBLIC_BUILD)
bool CheckMovement(const Terrain& terrain) {
    const Player spawn = StartingPlayer(terrain, View::Spawn);
    const Camera3D camera = PlayerCamera(spawn);
    Player straight = spawn;
    Player diagonal = spawn;
    Player sprint = spawn;
    for (int i = 0; i < 20; ++i) MovePlayer(terrain, straight, 0, 1, {}, 1.0f / 20.0f);
    for (int i = 0; i < 60; ++i) MovePlayer(terrain, diagonal, 1, 1, {}, 1.0f / 60.0f);

    for (int i = 0; i < 60; ++i) MovePlayer(terrain,sprint,1,1,{},1.0f/60.0f,true);

    Player limited = spawn;
    MovePlayer(terrain, limited, 0, 0, {0, -10000}, 1.0f / 30.0f);
    const bool upperPitch = limited.pitch == kPitchLimit;
    MovePlayer(terrain, limited, 0, 0, {0, 10000}, 1.0f / 30.0f);
    const bool lowerPitch = limited.pitch == -kPitchLimit;
    limited.feet = {Terrain::walkLimit, terrain.Height(Terrain::walkLimit, 40), 40};
    MovePlayer(terrain, limited, 1, 0, {}, 1.0f / 30.0f);
    const bool boundary = limited.feet.x == Terrain::walkLimit;
    const Player beforeStall = limited;
    MovePlayer(terrain, limited, -1, 1, {100, -100}, 1.0f);

    Player look20 = spawn;
    Player look60 = spawn;
    MovePlayer(terrain, look20, 0, 0, {80, -40}, 1.0f / 20.0f);
    MovePlayer(terrain, look60, 0, 0, {80, -40}, 1.0f / 60.0f);
    Player shore = StartingPlayer(terrain, View::Shore);
    for (int i = 0; i < 600; ++i) MovePlayer(terrain, shore, 0, 1, {}, 1.0f / 30.0f);
    const Vector3 stopped = shore.feet;
    MovePlayer(terrain, shore, 0, 1, {}, 1.0f / 30.0f);
    Player sprintShore = StartingPlayer(terrain,View::Shore);
    for (int i = 0; i < 600; ++i) MovePlayer(terrain,sprintShore,0,1,{},1.0f/30.0f,true);
    const bool lakeBlocked = terrain.Height(0, -27) < Terrain::shoreLimit
        && shore.feet.y >= Terrain::shoreLimit && shore.feet.y < 0.1f
        && Vector3Distance(stopped, shore.feet) == 0.0f;
    const float a = terrain.heights[0], b = terrain.heights[1];
    const float c = terrain.heights[Terrain::resolution], d = terrain.heights[Terrain::resolution+1];
    const bool triangles = std::abs(terrain.Height(-127.5f,-127.5f) - (0.5f*a + 0.25f*b + 0.25f*c)) < 0.0001f
        && std::abs(terrain.Height(-126.5f,-126.5f) - (0.25f*b + 0.25f*c + 0.5f*d)) < 0.0001f;
    return Vector3Distance(camera.position,kSpawnEye) < 0.000001f
           && look20.feet.y == spawn.feet.y
           && std::abs(camera.position.y - spawn.feet.y - kEyeHeight) < 0.0001f
           && camera.position.z == spawn.feet.z && lakeBlocked && triangles
           && camera.fovy == 60.0f && camera.target.z < camera.position.z
           && std::abs(std::hypot(straight.feet.x-spawn.feet.x,straight.feet.z-spawn.feet.z) - kWalkSpeed) < 0.0003f
           && std::abs(std::hypot(sprint.feet.x-spawn.feet.x,sprint.feet.z-spawn.feet.z) - kSprintSpeed) < 0.0003f
           && sprint.feet.y == terrain.Height(sprint.feet.x,sprint.feet.z)
           && sprintShore.feet.y >= Terrain::shoreLimit && sprintShore.feet.y < 0.2f
           && std::abs(std::hypot(diagonal.feet.x-spawn.feet.x, diagonal.feet.z-spawn.feet.z) - kWalkSpeed) < 0.0001f
           && diagonal.feet.x > spawn.feet.x && diagonal.feet.z < spawn.feet.z
           && straight.feet.y == terrain.Height(straight.feet.x, straight.feet.z)
           && diagonal.feet.y == terrain.Height(diagonal.feet.x, diagonal.feet.z)
           && straight.feet.y != spawn.feet.y
           && upperPitch && lowerPitch && boundary
           && Vector3Distance(limited.feet, beforeStall.feet) == 0.0f
           && limited.pitch == beforeStall.pitch && limited.yaw == beforeStall.yaw
           && look20.yaw == look60.yaw && look20.pitch == look60.pitch
           && look20.yaw > 0.0f && look20.pitch > 0.0f;
}

#endif

#if defined(CGAME_DEV_UI)
bool RebuildEnvironment(App& app,const EnvironmentSettings& settings,bool preservePose = false) {
    auto& ui = app.inspector;
    if (!ValidateEnvironment(settings,ui.status)) return false;

    const double start = GetTime();
    const Terrain terrain(settings.shape);
    if (!app.landscape->RebuildGeometry(terrain,settings)) {
        ui.status = "Rebuild failed. Previous landscape retained.";
        return false;
    }

    const float previousHeight = app.terrain.Height(app.player.feet.x,app.player.feet.z);
    app.terrain = terrain;
    app.cameraPipeline->ResetAdaptation();
    app.cameraPipeline->ResetShutter();
    app.handheld = {};
    app.audio.StopSteps();
    app.lookCycle = 0;
    app.landscape->ClearForestFlicker();
    app.forestFlickerStep = -1;
    ui.applied = settings;
    ui.draft = settings;
    ui.pending = false;
    ui.liveChanged = false;
    ui.ClearEditor();

    const float height = terrain.Height(app.player.feet.x,app.player.feet.z);
    bool relocated = height < Terrain::shoreLimit;
    if (relocated) {
        const Player spawn = StartingPlayer(terrain,View::Spawn);
        app.player.feet = spawn.feet;
        TraceLog(LOG_INFO,"INSPECTOR: submerged walking position moved to spawn");
    } else if (!preservePose || previousHeight != height) {
        app.player.feet.y = height;
    }
    if (!preservePose && app.flight && std::abs(app.flight->feet.x) <= Terrain::halfSize &&
                      std::abs(app.flight->feet.z) <= Terrain::halfSize) {
        const float minimum = terrain.Height(app.flight->feet.x,app.flight->feet.z)+0.3f-kEyeHeight;
        if (app.flight->feet.y < minimum) {
            app.flight->feet.y = minimum;
            relocated = true;
        }
    }
    const double ms = (GetTime()-start)*1000;
    ui.status = TextFormat("Applied in %.1f ms%s",ms,relocated ? " (camera adjusted)" : "");
    TraceLog(LOG_INFO,"INSPECTOR: %s",ui.status.c_str());
    return true;
}

#endif

const EnvironmentSettings& ActiveSettings(const App& app) {
#if defined(CGAME_DEV_UI)
    return app.inspector.applied;
#else
    return app.startupSettings;
#endif
}

void CycleLook(App& app) {
    const int nextLook = (app.lookCycle+1)%3;
    EnvironmentSettings next = nextLook == 0 ? EnvironmentSettings{} : StylizedV1();
    if (nextLook == 2) next.look.cameraMode = static_cast<int>(CameraLookMode::Raw);
#if defined(CGAME_DEV_UI)
    if (!RebuildEnvironment(app,next,true)) return;
#else
    if (!app.landscape->RebuildGeometry(app.terrain,next)) return;
    app.startupSettings = next;
    app.cameraPipeline->ResetAdaptation();
    app.cameraPipeline->ResetShutter();
    app.handheld = {};
    app.audio.StopSteps();
    app.landscape->ClearForestFlicker();
    app.forestFlickerStep = -1;
#endif
    app.lookCycle = nextLook;
}

void StartMassifMotion(App& app) {
    app.initialMotionConsumed = true;
    if (app.options.reducedMotion) return;
#if defined(CGAME_DEV_UI)
    if (!app.inspector.massifMotionEnabled) return;
    app.massifDegrees = app.inspector.massifMotionDegrees;
    app.massifSeconds = app.inspector.massifMotionSeconds;
#endif
    app.massifStartedAt = GetTime();
}

void UpdateMassifMotion(App& app) {
    bool start = app.options.frameLimit == 0 && app.captured;
#if defined(CGAME_DEV_UI)
    start = start || (app.options.animateMassif && app.frame == 1);
#endif
    if (!app.initialMotionConsumed && start) StartMassifMotion(app);
    if (app.massifStartedAt < 0 && app.forestFlickerStep < 0) return;
    float yaw = 0;
    int flickerStep = -1;
    if (app.options.reducedMotion) app.massifStartedAt = -1;
#if defined(CGAME_DEV_UI)
    if (!app.inspector.massifMotionEnabled) app.massifStartedAt = -1;
#endif
    if (app.massifStartedAt >= 0) {
        constexpr double flickerSeconds = 3;
        constexpr int flickersPerSecond = 8;
        const double elapsed = GetTime()-app.massifStartedAt;
        const double phase = elapsed/app.massifSeconds;
        const double sinceMassifFinished = elapsed-2.0*app.massifSeconds;
        if (phase < 2) {
            const double leg = phase <= 1 ? phase : 2-phase;
            yaw = app.massifDegrees*static_cast<float>(leg*leg*(3-2*leg));
        }
        if (sinceMassifFinished >= 0 && sinceMassifFinished < flickerSeconds)
            flickerStep = static_cast<int>(sinceMassifFinished*flickersPerSecond);
        if (sinceMassifFinished >= flickerSeconds) app.massifStartedAt = -1;
    }
    if (flickerStep != app.forestFlickerStep) {
        app.forestFlickerStep = flickerStep;
        if (flickerStep < 0) {
            app.landscape->ClearForestFlicker();
        } else {
            const auto& shape = ActiveSettings(app).shape;
            // Bounded deterministic sequence with distinct seeds, excluding the applied seed.
            const int seed = (shape.forestSeed+1+(flickerStep*7919)%999999)%1000000;
            app.landscape->SetForestFlicker(app.terrain,shape,seed);
        }
    }
    app.landscape->SetMassifYaw(yaw);
}

#if defined(CGAME_DEV_UI)
void UpdateInspector(App& app) {
    auto& ui = app.inspector;
    const InspectorAction action = ui.action;
    ui.action = InspectorAction::None;
    switch (action) {
        case InspectorAction::Apply: {
            const EnvironmentSettings draft = ui.draft;
            RebuildEnvironment(app,draft);
            break;
        }
        case InspectorAction::Reset:
            RebuildEnvironment(app,{});
            break;
        case InspectorAction::Load: {
            EnvironmentSettings next;
            if (LoadEnvironment(std::string("presets/")+ui.name+".env",next,ui.status)) {
                RebuildEnvironment(app,next);
            }
            break;
        }
        case InspectorAction::Capture:
            ui.cleanFrame = true;
            break;
        case InspectorAction::ReloadLut:
            app.cameraPipeline->RequestLutReload();
            ui.status = "LUT reload requested.";
            break;
        case InspectorAction::Histogram:
            ui.histogramPending = true;
            break;
        case InspectorAction::ReplayMassif:
            StartMassifMotion(app);
            break;
        case InspectorAction::Refocus:
            app.cameraPipeline->ResetFocus();
            break;
        case InspectorAction::ResetAdaptation:
            app.cameraPipeline->ResetAdaptation();
            break;
        case InspectorAction::None:
            break;
    }
    if (ui.liveChanged) {
        app.landscape->SetLook(ui.applied.look);
        ui.liveChanged = false;
    }
}

void LogInspectorMemory(int iteration) {
#if defined(__APPLE__)
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(),TASK_VM_INFO,reinterpret_cast<task_info_t>(&info),&count) == KERN_SUCCESS) {
        TraceLog(LOG_INFO,"INSPECTOR: rebuild %d current footprint %.2f MiB",iteration,info.phys_footprint/1048576.0);
    }
#else
    (void)iteration;
#endif
}

bool CheckInspector(App& app) {
    if (!CheckCameraHeadroom()) return false;
    if (!CheckCrownExposure()) {
        TraceLog(LOG_ERROR,"INSPECTOR: crown exposure primitive check failed");
        return false;
    }
    const EnvironmentSettings defaults;
    std::string error;
    EnvironmentSettings roundTrip;
    const auto serialized = SerializeEnvironment(defaults);
    EnvironmentSettings previous = defaults;
    previous.shape.lakeX = 44;
    if (LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        error.find("retired") == std::string::npos) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.snowline != -1 || roundTrip.look.focalLength != historicalFocalLengthMm ||
        roundTrip.shape.mountainHeight != defaults.shape.mountainHeight ||
        roundTrip.shape.massifRotation != defaults.shape.massifRotation) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.snowline != -1) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.focalLength != 24 || roundTrip.shape.stoneDensity != 1 ||
        roundTrip.look.waterClarity != 0.95f) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.forestLighting || roundTrip.look.ridgeMaterial || roundTrip.look.cloudOpacity) return false;
    const auto off = SerializeEnvironment(roundTrip);
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        SerializeEnvironment(roundTrip) != off) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.cameraMode != 0 || roundTrip.look.focalLength != defaults.look.focalLength) return false;
    const auto legacySettings = SerializeEnvironment(StylizedV1());
    const std::string migrated = SerializeEnvironment(roundTrip);
    if (migrated.substr(0,migrated.find("cameraMode=")) != legacySettings.substr(0,legacySettings.find("cameraMode=")))
        return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.cameraMode != 2 || roundTrip.look.cameraHeadroom != 0 ||
        roundTrip.look.cameraToe != 0) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        SerializeEnvironment(roundTrip) != legacySettings) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        SerializeEnvironment(roundTrip) != SerializeEnvironment({PhotorealV1Shape(),PhotorealV1Look()})) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        SerializeEnvironment(roundTrip) != SerializeEnvironment({PhotorealV1Shape(),Photoreal2Look()})) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        SerializeEnvironment(roundTrip) != SerializeEnvironment({PhotorealV1Shape(),PhotorealV4Look()})) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        SerializeEnvironment(roundTrip) != SerializeEnvironment({PhotorealV1Shape(),PhotorealV5Look()})) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        SerializeEnvironment(roundTrip) != serialized || SerializeEnvironment(ActiveSettings(app)) != serialized) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.cameraSmearStrength != 0.28f || roundTrip.look.cameraLensDirt != 0.26f ||
        roundTrip.look.aeStrength != defaults.look.aeStrength) return false;
    if (roundTrip.look.cameraFocusMode || roundTrip.look.cameraDefocus) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.cameraFocusMode != 2 || roundTrip.look.cameraDefocus != 1) return false;
    auto invalidFocus = roundTrip;
    invalidFocus.look.cameraFocusSettle = std::numeric_limits<float>::infinity();
    if (ValidateEnvironment(invalidFocus,error)) return false;
    const auto autofocus = SerializeEnvironment(roundTrip);
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.cameraMotionBlur != 1 || roundTrip.look.cameraHandheldRoll != 0.5f ||
        roundTrip.look.cameraFocusHunt != defaults.look.cameraFocusHunt) return false;
    const auto motion = SerializeEnvironment(roundTrip);
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error) ||
        roundTrip.look.cameraCodecStrength != 1 || roundTrip.look.cameraCodecChroma != 0.9f ||
        roundTrip.look.cameraHandheld != defaults.look.cameraHandheld) return false;
    const auto compression = SerializeEnvironment(roundTrip);
    if (!ParseEnvironment(compression,roundTrip,error) || SerializeEnvironment(roundTrip) != compression ||
        ParseEnvironment(compression.substr(0,compression.find("cameraCodecQuantize=")),roundTrip,error) ||
        ParseEnvironment(compression+"cameraCodecStrength=0\n",roundTrip,error)) return false;
    auto invalidCodec = roundTrip;
    invalidCodec.look.cameraCodecChroma = std::numeric_limits<float>::infinity();
    if (ValidateEnvironment(invalidCodec,error)) return false;
    invalidCodec.look.cameraCodecChroma = 1.01f;
    if (ValidateEnvironment(invalidCodec,error)) return false;
    if (!ParseEnvironment(motion,roundTrip,error)) return false;
    auto invalidMotion = roundTrip;
    invalidMotion.look.cameraMotionSpan = 13;
    if (ValidateEnvironment(invalidMotion,error)) return false;
    invalidMotion = roundTrip;
    invalidMotion.look.cameraShutterMs = std::numeric_limits<float>::quiet_NaN();
    if (ValidateEnvironment(invalidMotion,error)) return false;
    if (!ParseEnvironment(motion,roundTrip,error) || SerializeEnvironment(roundTrip) != motion ||
        ParseEnvironment(motion.substr(0,motion.find("cameraMotionSpan=")),roundTrip,error)) return false;
    if (!ParseEnvironment(autofocus,roundTrip,error) || SerializeEnvironment(roundTrip) != autofocus ||
        ParseEnvironment(autofocus.substr(0,autofocus.find("cameraFocusHunt=")),roundTrip,error)) return false;
    if (!LoadEnvironment("presets/test-fixture.env",roundTrip,error)) return false;
    const auto trial = SerializeEnvironment(roundTrip);
    if (!ParseEnvironment(trial,roundTrip,error) || SerializeEnvironment(roundTrip) != trial ||
        ParseEnvironment(trial.substr(0,trial.find("cameraLensDirt=")),roundTrip,error) ||
        ParseEnvironment(trial+"cameraLensDirt=0\n",roundTrip,error)) return false;
    CycleLook(app);
    if (SerializeEnvironment(app.inspector.applied) != legacySettings) return false;
    CycleLook(app);
    auto raw = StylizedV1();
    raw.look.cameraMode = static_cast<int>(CameraLookMode::Raw);
    if (SerializeEnvironment(app.inspector.applied) != SerializeEnvironment(raw)) return false;
    CycleLook(app);
    if (SerializeEnvironment(app.inspector.applied) != serialized) return false;
    if (!ParseEnvironment(serialized,roundTrip,error) || SerializeEnvironment(roundTrip) != serialized) return false;
    if (ParseEnvironment(serialized+"relief=1\n",roundTrip,error) ||
        ParseEnvironment("cgame-environment 14\n",roundTrip,error) ||
        ParseEnvironment("cgame-environment 1\nrelief=1\n",roundTrip,error)) return false;
    auto unsafeLut = defaults;
    unsafeLut.look.cameraLut = "../invalid.cube";
    if (ParseEnvironment(SerializeEnvironment(unsafeLut),roundTrip,error) ||
        ParseEnvironment(serialized.substr(0,serialized.rfind("cameraDither=")),roundTrip,error)) return false;
    EnvironmentSettings invalid = defaults;
    invalid.shape.lakeX = -1;
    if (RebuildEnvironment(app,invalid) || SerializeEnvironment(app.inspector.applied) != serialized) return false;

    invalid = defaults;
    invalid.look.focalLength = 0;
    if (ValidateEnvironment(invalid,error)) return false;

    EnvironmentSettings sample;
    sample.shape.mountainHeight = 1.25f;
    sample.shape.relief = 1.42f;
    sample.shape.trees = 0.72f;
    sample.shape.forestSeed = 42;
    sample.look.sky = {0.18f,0.40f,0.65f};
    sample.look.water = {0.14f,0.29f,0.35f};
    std::string saved;
    if (!SaveEnvironmentPreset("task007-smoke",sample,saved,error) ||
        !LoadEnvironment("presets/"+saved+".env",roundTrip,error) ||
        SerializeEnvironment(roundTrip) != SerializeEnvironment(sample) ||
        !RebuildEnvironment(app,roundTrip) || !RebuildEnvironment(app,defaults)) return false;

    const Player spawn = app.player;
    if (!RebuildEnvironment(app,previous)) return false;
    EnvironmentSettings widened = previous;
    widened.shape.lakeX = 59;
    widened.shape.lakeZ = 41;
    const Terrain widerLake(widened.shape);
    bool foundBank = false;
    for (int x = 20; x <= 59; ++x) {
        if (app.terrain.Height(x,-27) >= 0 && widerLake.Height(x,-27) < Terrain::shoreLimit) {
            app.player.feet = {static_cast<float>(x),app.terrain.Height(x,-27),-27};
            app.player.yaw = 0.4f;
            foundBank = true;
            break;
        }
    }
    app.flight = Player{{12,100,-14},0.6f,-0.1f};
    if (!foundBank || !RebuildEnvironment(app,widened) || app.player.yaw != 0.4f ||
        app.player.feet.y < Terrain::shoreLimit ||
        app.flight->feet.y != 100 || app.flight->yaw != 0.6f) return false;
    app.flight.reset();
    app.player = spawn;
    app.inspector.action = InspectorAction::Reset;
    UpdateInspector(app);
    if (SerializeEnvironment(app.inspector.applied) != serialized ||
        SerializeEnvironment(app.inspector.draft) != serialized) return false;

    LogInspectorMemory(0);
    for (int i = 0; i < 60; ++i) {
        EnvironmentSettings candidate = defaults;
        switch (i%10) {
            case 0: candidate.shape.mountainHeight = 0.5f; candidate.shape.mountainWidth = 0.6f; break;
            case 1: candidate.shape.relief = 0.3f; break;
            case 2: candidate.shape.relief = 2; break;
            case 3: candidate.shape.trees = 0; candidate.shape.grass = 0; candidate.shape.stoneDensity = 0; break;
            case 4: candidate.shape.stoneDensity = 2; candidate.shape.bankIrregularity = 1.4f;
                    candidate.shape.forestSunInfluence = 0; candidate.shape.forestClusterVariation = 1;
                    candidate.look.cloudOpacity = 0.8f; candidate.look.ridgeMaterial = 1; break;
            case 9: if (i < 59) { candidate.look.snowline = 0; candidate.shape.rearYaw += 1; } break;
            case 5: candidate.shape.sunElevation = 10; candidate.shape.sunAzimuth = 10; break;
            case 6: candidate.shape.lakeX = 59; candidate.shape.lakeZ = 41; break;
            case 7: candidate.shape.lakeX = 24; candidate.shape.lakeZ = 17; break;
            case 8: candidate.shape.relief = 1.3f; candidate.shape.grass = 1.5f;
                    candidate.shape.forestSeed = 42; candidate.look.sky = {0.15f,0.3f,0.55f}; break;
            default: break;
        }
        const auto text = SerializeEnvironment(candidate);
        if (!ParseEnvironment(text,roundTrip,error) || SerializeEnvironment(roundTrip) != text ||
            !RebuildEnvironment(app,roundTrip)) return false;
        const auto camera = PlayerCamera(app.player,LensVerticalFov(app.landscape->FocalLength(),16.0f/9.0f));
        auto look = candidate.look;
        look.cameraMode = i%5 == 0 ? 0 : 2;
        look.cameraResolution = i%4;
        look.cameraHeadroom = (i%3 == 0);
        look.cameraExposure = i*0.005f;
        app.cameraPipeline->DrawWorld(*app.landscape,camera,CameraFor(look),look,false,0);
        if (look.cameraMode && app.cameraPipeline->SceneWidth() != CameraFor(look).width) {
            EndDrawing();
            return false;
        }
        app.cameraPipeline->Present();
        EndDrawing();
        if ((i+1)%5 == 0) LogInspectorMemory(i+1);
    }
    const auto readFrame = [&]() {
        const auto camera = PlayerCamera(app.player,LensVerticalFov(app.landscape->FocalLength(),16.0f/9.0f));
        app.cameraPipeline->DrawWorld(*app.landscape,camera,CameraFor(defaults.look),defaults.look,false,0);
        app.cameraPipeline->Present();
        rlDrawRenderBatchActive();
        const Image image = LoadImageFromScreen();
        EndDrawing();
        return image;
    };
    const Image baseline = readFrame();
    auto liveEdit = defaults.look;
    liveEdit.forestLighting = 0;
    liveEdit.ridgeMaterial = 0;
    liveEdit.cloudOpacity = 0;
    app.landscape->SetLook(liveEdit);
    const Image snow = readFrame();
    liveEdit = defaults.look;
    liveEdit.focalLength = 35;
    app.landscape->SetLook(liveEdit);
    const Image lens = readFrame();
    app.landscape->SetLook(defaults.look);
    const Image reset = readFrame();
    const size_t bytes = static_cast<size_t>(GetRenderWidth())*GetRenderHeight()*4;
    const bool imagesValid = IsImageValid(baseline) && IsImageValid(snow) &&
                             IsImageValid(lens) && IsImageValid(reset);
    const bool materialChanged = imagesValid && std::memcmp(baseline.data,snow.data,bytes) != 0;
    const bool lensChanged = imagesValid && std::memcmp(baseline.data,lens.data,bytes) != 0;
    const bool resetMatches = imagesValid && std::memcmp(baseline.data,reset.data,bytes) == 0;
    const bool live = materialChanged && lensChanged && resetMatches;
    if (!live) TraceLog(LOG_WARNING,"INSPECTOR: frame comparison material=%d lens=%d reset=%d",
                        materialChanged,lensChanged,resetMatches);
    UnloadImage(baseline);
    UnloadImage(snow);
    UnloadImage(lens);
    const bool savedReset = !app.options.screenshotPath ||
        (imagesValid && ExportImage(reset,app.options.screenshotPath));
    UnloadImage(reset);
    if (!live || !savedReset || !app.landscape->Ready()) {
        TraceLog(LOG_ERROR,"INSPECTOR: live frame, reset capture, or active scene validation failed");
        return false;
    }
    app.inspector.applied.look = defaults.look;
    app.inspector.draft.look = defaults.look;
    return SerializeEnvironment(app.inspector.applied) == serialized;
}
bool CheckFocusScene(App& app) {
    auto look = app.inspector.applied.look;
    look.cameraFocusMode = 2;
    look.cameraDefocus = 1;
    look.cameraFocusRadius = 5;
    look.cameraFocusSettle = 0.9f;
    look.cameraFocusHunt = 0.65f;
    const float fov = LensVerticalFov(look.focalLength,16.0f/9.0f);
    Player subject = StartingPlayer(app.terrain,View::Focus);
    const Camera3D near = PlayerCamera(subject,fov);
    const Camera3D far = PlayerCamera(StartingPlayer(app.terrain,View::Trees),fov);
    auto& pipeline = *app.cameraPipeline;
    float settledNear = 0, settledFar = 0;
    for (int tick=0;tick<135;++tick) {
        const bool aimNear = tick>=15 && tick<75;
        pipeline.DrawWorld(*app.landscape,aimNear ? near : far,CameraFor(look),look,false,0,1.0f/30);
        pipeline.Present();
        if (tick==14 || tick==15 || tick==21 || tick==29 || tick==44 || tick==74 || tick==75 || tick==84 || tick==104 || tick==134) {
            const Vector2 state = pipeline.ReadFocus();
            std::printf("SCENE FOCUS frame=%d inverse=%.5f velocity=%.5f\n",tick,state.x,state.y);
            if (tick==74) settledNear = state.x;
            if (tick==134) settledFar = state.x;
            if (app.options.screenshotPath) {
                const auto path = std::string(app.options.screenshotPath)+"-"+std::to_string(tick)+".png";
                TakeScreenshot(path.c_str());
            }
        }
        EndDrawing();
    }
    return settledNear > settledFar+0.05f;
}

bool CheckAdaptation(App& app) {
    if (!CameraPipeline::CheckAdaptationMeter()) return false;
    auto look = app.inspector.applied.look;
    auto settings = CameraFor(look);
    const float fov = LensVerticalFov(look.focalLength,16.0f/9.0f);
    const Camera3D meadow = PlayerCamera(StartingPlayer(app.terrain,View::Shore),fov);
    Camera3D sun = meadow;
    sun.target = Vector3Add(sun.position,app.landscape->DirectionToSun());
    auto& pipeline = *app.cameraPipeline;
    const auto draw = [&](Camera3D camera,float dt) {
        pipeline.DrawWorld(*app.landscape,camera,settings,look,false,0,dt);
        pipeline.Present();
    };
    look.aeStrength = 0.2f;
    look.aeReference = 0;
    look.aeBrightenLimit = 2;
    look.aeBrightenTime = 0.1f;
    look.sunRecovery = 0;
    for (int i=0;i<32;++i) {
        draw(meadow,1.0f/30);
        EndDrawing();
    }
    const float calibration = pipeline.ReadAdaptation().x;
    const float anchor = -calibration/0.2f-0.09f;
    std::printf("ADAPT calibration: %.5f log2 (probe correction %.5f)\n",anchor,calibration);
    look.aeReference = anchor;
    look.aeBrightenTime = 0.85f;
    look.aeBrightenLimit = 0.65f;
    bool ok = calibration > 0.05f && calibration < 1.7f;
    for (int mode=0;mode<4;++mode) {
        pipeline.ResetAdaptation();
        look.aeStrength = (mode & 1) ? 0.5f : 0;
        look.sunRecovery = (mode & 2) ? 0.075f : 0;
        Vector2 held{}, recovered{};
        for (int tick=0;tick<=221;++tick) {
            const bool lookingAtSun = tick>=30 && tick<120;
            draw(lookingAtSun ? sun : meadow,1.0f/30);
            const bool sample = tick==29 || tick==30 || tick==119 || tick==120 ||
                                tick==135 || tick==165 || tick==210 || tick==221;
            if (sample) {
                const Vector2 state = pipeline.ReadAdaptation();
                std::printf("ADAPT mode=%d frame=%d ev=%.5f overload=%.5f\n",mode,tick,state.x,state.y);
                if (app.options.screenshotPath) {
                    const auto path = std::string(app.options.screenshotPath)+"-"+std::to_string(mode)+"-"+std::to_string(tick)+".png";
                    TakeScreenshot(path.c_str());
                }
                if (tick==119) held = state;
                if (tick==221) recovered = state;
            }
            EndDrawing();
        }
        ok = ok && ((mode & 1) ? held.x < -0.10f && recovered.x > held.x+0.08f : held.x == 0);
        ok = ok && ((mode & 2) ? held.y > 0.25f && recovered.y < 0.03f : held.y == 0);
    }
    pipeline.ResetAdaptation();
    look.aeStrength = 0;
    look.cameraShafts = 0;
    for (int i=0;i<30;++i) {
        draw(sun,1.0f/30);
        EndDrawing();
    }
    const auto independent = pipeline.ReadAdaptation();
    std::printf("ADAPT shafts off ev=%.5f overload=%.5f\n",independent.x,independent.y);
    const float expectedWash = 1.0f-std::exp(-(29.0f/30)/look.sunAttackTime);
    return ok && independent.x == 0 && std::abs(independent.y-expectedWash) < 0.02f;
}

#endif

#if defined(__EMSCRIPTEN__)
EM_JS(int, ConfigureBrowserGamut, (), {
    const gl = GL.currentContext?.GLctx;
    Module.configureCanvasGamut(gl);
    return gl?.drawingBufferColorSpace === "display-p3";
});

#if !defined(CGAME_PUBLIC_BUILD)
EM_JS(int, BrowserCameraLookMode, (), {
    const look = new URLSearchParams(location.search).get("look");
    return ["raw","identity","daylight","digital","film","hybrid"].indexOf(look);
});

EM_JS(int, BrowserOpticalTrial, (), {
    const mode = new URLSearchParams(location.search).get("optics");
    return mode === "1" ? 1 : mode === "0" ? 0 : -1;
});

EM_JS(int, BrowserMotionTrial, (), {
    const value = new URLSearchParams(location.search).get("motion-trial");
    return value === "1" ? 1 : value === "2" ? 2 : 0;
});

EM_JS(int, BrowserCompressionTrial, (), {
    const value = new URLSearchParams(location.search).get("compression");
    return value === "0" ? 0 : value === "1" ? 1 : value === "2" ? 2 : -1;
});

EM_JS(int, BrowserFocusTrial, (), {
    const value = new URLSearchParams(location.search).get("focus");
    return value === "0" ? 0 : value === "1" ? 1 : value === "2" ? 2 : value === "only" ? 3 : -1;
});

EM_JS(int, BrowserAdaptation, (), {
    return new URLSearchParams(location.search).get("adaptation") === "1";
});

EM_JS(int, BrowserCameraHeadroom, (), {
    const setting = new URLSearchParams(location.search).get("headroom");
    return setting === "1" ? 1 : setting === "0" ? 0 : -1;
});

EM_JS(int, BrowserShaftPreview, (), {
    const setting = new URLSearchParams(location.search).get("shaft-preview");
    return setting === "1" ? 1 : setting === "0" ? 0 : -1;
});

#endif

// raylib 6.2's web backend retains only the last locked mouse event. Read the
// shell's accumulated displacement and live key state independently of drawing.
EM_JS(float, BrowserAudioVolume, (), { return Module.audioVolume(); });

EM_JS(int, ReadBrowserInput, (float* delta), {
    const input = Module.walkInput;
    HEAPF32[delta >> 2] = input.x;
    HEAPF32[(delta >> 2) + 1] = input.y;
    input.x = 0;
    input.y = 0;
    const toggle = input.toggleLook;
    input.toggleLook = false;
    return (Module.audioMuted() ? 1024 : 0) | ((!document.hasFocus() || document.hidden) ? 512 : 0) | (Module.reducedMotion() ? 128 : 0) | (input.active() ? 16 | input.keys | (toggle ? 256 : 0) : 0);
});
#else
void UpdateNativeInput(App& app, float dt) {
    if (app.options.frameLimit > 0) return; // deterministic screenshot and smoke views
#if defined(CGAME_DEV_UI)
    auto& ui = app.inspector;
    if (!IsWindowFocused()) ui.restoreCapture = false;
    if (IsWindowFocused() && IsKeyPressed(KEY_F3)) {
        if (ui.open) {
            ui.open = false;
            ui.ClearEditor();
            if (ui.restoreCapture) {
                DisableCursor();
                app.captured = true;
                app.discardNextMouseDelta = true;
            }
        } else {
            ui.open = true;
            ui.restoreCapture = app.captured;
            if (app.captured) EnableCursor();
            app.captured = false;
        }
        return;
    }
    if (ui.open) return;
#endif
    if (!IsWindowFocused() || IsKeyPressed(KEY_ESCAPE)) {
        if (app.captured) EnableCursor();
        app.captured = false;
        return;
    }
    if (!app.captured && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        DisableCursor();
        app.captured = true;
        app.discardNextMouseDelta = true;
        return;
    }
    if (IsKeyPressed(KEY_M)) app.audio.muted = !app.audio.muted;
    if (app.captured && IsKeyPressed(KEY_G)) CycleLook(app);
    if (IsKeyPressed(KEY_F1)) app.showOverlay = !app.showOverlay;
    if (IsKeyPressed(KEY_F2)) {
        // Flight gets its own pose so landing never alters the walking state.
        app.cameraPipeline->ResetAdaptation();
        if (app.flight) app.flight.reset();
        else app.flight = app.player;
        return;
    }
    if (!app.captured || app.frame == 0) return;

    const Vector2 mouse = app.discardNextMouseDelta ? Vector2{} : GetMouseDelta();
    app.discardNextMouseDelta = false;
    const float side = IsKeyDown(KEY_D) - IsKeyDown(KEY_A);
    const float forward = IsKeyDown(KEY_W) - IsKeyDown(KEY_S);
    if (!app.flight) {
        const bool sprint = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        MoveWithAudio(app,side,forward,mouse,dt,sprint);
        return;
    }
    if (dt <= 0.0f || dt > kMaxInputInterval) return;
    Player& flight = *app.flight;
    Look(flight, mouse);
    const float vertical = IsKeyDown(KEY_SPACE) - (IsKeyDown(KEY_Q) || IsKeyDown(KEY_LEFT_CONTROL));
    const float speed = IsKeyDown(KEY_LEFT_SHIFT) ? 26.0f : 8.0f;
    const float scale = speed * dt / std::max(1.0f, std::sqrt(side*side + forward*forward + vertical*vertical));
    const float x = flight.feet.x + (std::cos(flight.yaw)*side + std::sin(flight.yaw)*forward)*scale;
    const float z = flight.feet.z + (std::sin(flight.yaw)*side - std::cos(flight.yaw)*forward)*scale;
    flight.feet = {Clamp(x,-256,256), Clamp(flight.feet.y + vertical*scale,0,160), Clamp(z,-256,256)};
}
#endif

#if !defined(CGAME_PUBLIC_BUILD)
void DrawOverlay(const App& app, float dt) {
    DrawRectangle(6, 6, 490, 72, {0, 0, 0, 140});
    DrawText(TextFormat("Frame %.1f ms | target %d FPS", dt * 1000.0f, kTargetFps),
             12, 12, 18, RAYWHITE);
    DrawText(TextFormat("raylib %s | %s | %dx%d", RAYLIB_VERSION, BackendName(), GetScreenWidth(),
                        GetScreenHeight()), 12, 38, 16, RAYWHITE);
    const char* controls = "Click to capture the mouse";
    if (app.captured) {
        controls = app.flight ? "Flight | Space up | Q down | Shift fast | F2 walk"
                              : "WASD walk | Shift sprint | Mouse look | Esc release";
    }
    DrawText(controls, 12, 59, 14, LIGHTGRAY);
}

#endif

constexpr int kCornerMargin = 10;
constexpr int kCornerFontSize = 12;

void DrawCornerText(const char* text, int x, int y, Color color) {
    DrawText(text,x+1,y+1,kCornerFontSize,{0,0,0,195});
    DrawText(text,x,y,kCornerFontSize,color);
}

void DrawRightCornerText(const char* text, int y, Color color) {
    DrawCornerText(text,GetScreenWidth()-kCornerMargin-MeasureText(text,kCornerFontSize),y,color);
}

void DrawFrame(App& app, float dt, double frameStart) {
    const float aspect = static_cast<float>(GetRenderWidth())/GetRenderHeight();
    const float fovy = LensVerticalFov(app.landscape->FocalLength(),aspect);
    const Player& view = app.flight ? *app.flight : app.player;
    Camera3D camera = PlayerCamera(view,fovy);
    bool replay = false;
#if defined(CGAME_DEV_UI)
    replay = app.options.motionReplay;
    if (replay) {
        Player scripted = view;
        // Rotate at 90 degrees/sec through the midpoint of the chosen view, then stop.
        const float t = float(std::min(app.frame,24)-12);
        if (app.options.motionReplay == 1) scripted.yaw += t*3.0f*DEG2RAD;
        if (app.options.motionReplay == 2) scripted.pitch += t*1.25f*DEG2RAD;
        camera = PlayerCamera(scripted,fovy);
        if (app.options.motionReplay == 3) {
            const Vector3 forward = Vector3Normalize(Vector3Subtract(camera.target,camera.position));
            camera.up = Vector3RotateByAxisAngle(camera.up,forward,(8+t)*DEG2RAD);
        }
    }
#endif
    const auto& look = ActiveSettings(app).look;
    const int phase = app.options.frameLimit > 0 || look.cameraGrainFreeze ? 0 :
                      static_cast<int>(std::fmod(GetTime()*look.cameraGrainRate,2147483647.0));
    auto cameraSettings = CameraFor(look);
#if defined(CGAME_DEV_UI)
    if (app.options.frameLimit == 0 && IsWindowFocused() && IsKeyDown(KEY_F4) && !app.inspector.cleanFrame)
        cameraSettings.mode = CameraLookMode::Raw;
    cameraSettings.clipping = app.inspector.open && IsWindowFocused() && IsKeyDown(KEY_F5) &&
                              !app.inspector.cleanFrame;
#endif
    UpdateMassifMotion(app);
    bool suppressAdaptation = app.options.reducedMotion;
#if defined(__EMSCRIPTEN__)
    suppressAdaptation = suppressAdaptation || app.adaptationSuspended;
#else
    suppressAdaptation = suppressAdaptation || (app.options.frameLimit == 0 && !IsWindowFocused());
#endif
    const bool motionAllowed = !suppressAdaptation && !app.flight &&
                               cameraSettings.mode != CameraLookMode::Raw &&
                               cameraSettings.mode != CameraLookMode::Identity &&
                               (replay || (app.options.frameLimit == 0 && app.captured));
    const float motionDt = replay ? 1.0f/30 : dt;
    camera = HandheldCamera(camera,look,app.handheld,view.feet,motionDt,motionAllowed);
    app.cameraPipeline->DrawWorld(*app.landscape,camera,cameraSettings,look,app.displayP3,phase,
                                  app.options.frameLimit > 0 ? 1.0f/30 : dt,suppressAdaptation,motionAllowed,motionDt,app.options.reducedMotion);
    app.cameraPipeline->Present();
    bool reference = false;
#if defined(CGAME_DEV_UI)
    auto& ui = app.inspector;
    if (ui.histogramPending) {
        ui.histogramPending = false;
        ui.ReadHistogram();
    }
    reference = ui.cleanFrame ||
        (app.options.reference && app.frame+1 == app.options.frameLimit);
    if (reference) {
        rlDrawRenderBatchActive();
        if (!CaptureEnvironment(ui.applied,camera,app.flight.has_value(),*app.cameraPipeline,phase,app.options.motionReplay,
                                app.frame,app.handheld.time,ui.status)) {
            TraceLog(LOG_ERROR,"INSPECTOR: %s",ui.status.c_str());
        }
        ui.cleanFrame = false;
    } else if (ui.open) {
        ui.Draw(fovy,*app.cameraPipeline,app.audio);
        DrawRightCornerText(TextFormat("%d FPS",GetFPS()),kCornerMargin,RAYWHITE);
        const int bottom = GetScreenHeight()-kCornerMargin-kCornerFontSize;
        constexpr double degrees = 180.0/std::numbers::pi;
        DrawCornerText(TextFormat("X %.9g   Y %.9g   Z %.9g",camera.position.x,camera.position.y,
                                  camera.position.z),kCornerMargin,bottom-15,RAYWHITE);
        DrawCornerText(TextFormat("Azimuth %.12g deg   Elevation %.12g deg",view.yaw*degrees,
                                  view.pitch*degrees),kCornerMargin,bottom,RAYWHITE);
    } else
#endif
#if !defined(CGAME_PUBLIC_BUILD)
    if (app.showOverlay) DrawOverlay(app, dt);
#else
    (void)dt;
    (void)frameStart;
#endif
    if (!reference)
        DrawRightCornerText("Work in progress",GetScreenHeight()-kCornerMargin-kCornerFontSize,
                            {245,245,245,185});

    ++app.frame;
#if !defined(CGAME_PUBLIC_BUILD)
    const bool lastFrame = app.options.frameLimit > 0 && app.frame >= app.options.frameLimit;
    if (lastFrame && app.options.screenshotPath) {
        rlDrawRenderBatchActive(); // 2D overlay is still batched until EndDrawing()
        TakeScreenshot(app.options.screenshotPath);
    }
    const int warmup = app.options.uncapped && app.options.frameLimit > 60 ? 60 : 1;
    if (app.frame > warmup) {
        if (app.options.uncapped) app.benchmarkIntervals.push_back(dt*1000.0);
        app.frameIntervalSum += dt;
        app.frameIntervalMax = std::max(app.frameIntervalMax, static_cast<double>(dt));
        app.cpuTimeSum += GetTime() - frameStart;
    }
    EndDrawing();

    if (lastFrame) {
        const int measured = app.frame - warmup;
        if (!app.benchmarkIntervals.empty()) {
            auto& intervals = app.benchmarkIntervals;
            std::sort(intervals.begin(),intervals.end());
            TraceLog(LOG_INFO,"BENCH: %d warmup frames, %zu samples, median %.2f ms, p95 %.2f ms",
                     warmup,intervals.size(),intervals[intervals.size()/2],
                     intervals[(intervals.size()-1)*95/100]);
        }
        TraceLog(LOG_INFO,
                 "SMOKE: %d frames, frame interval avg %.2f ms max %.2f ms, avg CPU update+draw %.3f ms",
                 app.frame, measured > 0 ? app.frameIntervalSum / measured * 1000.0 : 0.0,
                 app.frameIntervalMax * 1000.0, measured > 0 ? app.cpuTimeSum / measured * 1000.0 : 0.0);
        app.done = true;
    }
#else
    EndDrawing();
#endif
}

#if defined(__EMSCRIPTEN__)
bool RunBrowserFrame(double timestampMs, void* userData) {
    App& app = *static_cast<App*>(userData);
    const double frameStart = GetTime();
    const double now = timestampMs / 1000.0;
    const double inputInterval = now - app.lastInputTime;
    app.lastInputTime = now;

    float mouse[2]{};
    const int input = ReadBrowserInput(mouse);
    const bool captured = (input & 16) != 0;
    if (captured != app.captured) {
        app.audio.StopSteps();
        app.cameraPipeline->ResetFocus();
        app.cameraPipeline->ResetShutter();
        app.handheld = {};
    }
    app.captured = captured;
    app.options.reducedMotion = (input & 128) != 0;
    app.adaptationSuspended = (input & 512) != 0;
    if (input & 256) CycleLook(app);
    if (app.captured) {
        const float side = ((input & 8) != 0) - ((input & 2) != 0);
        const float forward = ((input & 1) != 0) - ((input & 4) != 0);
        MoveWithAudio(app,side,forward,{mouse[0],mouse[1]},inputInterval,(input & (32 | 64)) != 0);
    }

    app.audio.master = BrowserAudioVolume();
    app.audio.muted = (input & 1024) != 0;
    UpdateAudio(app,float(inputInterval),false);

    constexpr double period = 1.0 / kTargetFps;
    // Allow small rAF jitter. Retain the deadline phase across ordinary refreshes
    // and rebase after missed frames instead of drawing multiple frames to catch up.
    constexpr double tolerance = 0.001;
    if (now + tolerance < app.nextDrawTime) return true;
    if (now - app.nextDrawTime >= period) app.nextDrawTime = now;
    app.nextDrawTime += period;

    const float dt = app.frame > 0 ? now - app.lastDrawTime : 0.0f;
    app.lastDrawTime = now;
    DrawFrame(app, dt, frameStart);
    if (app.done) {
        app.landscape.reset();
        CloseWindow();
    }
    return !app.done;
}
#endif

} // namespace

int main(int argc, char** argv) {
    static App app; // Browser callbacks continue after main returns.
#if defined(CGAME_PUBLIC_BUILD)
    (void)argc;
    (void)argv;
    SetTraceLogLevel(LOG_WARNING);
#else
    app.options = ParseOptions(argc, argv);
    if (app.options.checkMovement) {
        const bool ok = CheckMovement(app.terrain);
        std::puts(ok ? "Movement check PASS" : "Movement check FAIL");
        return ok ? 0 : 1;
    }

#endif

    EnvironmentSettings settings;
#if defined(CGAME_DEV_UI)
    if (app.options.preset) {
        std::string error;
        if (!LoadEnvironment(app.options.preset,settings,error)) {
            std::fprintf(stderr,"Preset rejected: %s\n",error.c_str());
            return 2;
        }
        app.terrain = Terrain(settings.shape);
    }
#endif
#if !defined(CGAME_PUBLIC_BUILD)
    if (app.options.overrideCamera) SelectCameraLook(settings.look,app.options.camera.mode);
    if (app.options.overrideWidth) {
        constexpr int widths[]{960,800,640,480};
        settings.look.cameraResolution = static_cast<int>(std::find(std::begin(widths),std::end(widths),
                                                                      app.options.camera.width)-std::begin(widths));
    }
    if (app.options.camera.halfFloat) settings.look.cameraHeadroom = 1;
    if (app.options.camera.point) settings.look.cameraPoint = 1;
    if (app.options.overrideExposure) settings.look.cameraExposure = app.options.camera.exposure;
#endif
#if defined(CGAME_DEV_UI)
    app.inspector.applied = settings;
    app.inspector.draft = settings;
    if (app.options.inspectorView >= 0) {
        app.inspector.open = true;
        app.inspector.category = app.options.inspectorView;
        if (app.options.inspectorView == 12) app.inspector.page = 2;
    }
#endif
    InitWindow(kWindowWidth, kWindowHeight, "cgame - Himalayan Alpine Meadow");
#if defined(__EMSCRIPTEN__)
    app.displayP3 = ConfigureBrowserGamut();
#if !defined(CGAME_PUBLIC_BUILD)
    const int mode = BrowserCameraLookMode();
    if (mode >= 0) SelectCameraLook(settings.look,static_cast<CameraLookMode>(mode));
    const int headroom = BrowserCameraHeadroom();
    if (headroom >= 0) settings.look.cameraHeadroom = headroom;
    if (BrowserAdaptation()) {
        settings.look.aeReference = -3.354f;
        settings.look.aeStrength = 0.5f;
        settings.look.aeDarkenLimit = 0.9f;
        settings.look.aeBrightenLimit = 0.65f;
        settings.look.sunRecovery = 0.075f;
        settings.look.sunAttackTime = 0.18f;
        settings.look.sunReleaseTime = 0.7f;
    }
    const int opticalTrial = BrowserOpticalTrial();
    if (opticalTrial >= 0) {
        app.options.view = View::Solar;
        if (opticalTrial == 1) {
            settings.look.cameraSmearStrength = 0.28f;
            settings.look.cameraSmearWidth = 3.5f;
            settings.look.cameraSmearLength = 1.0f;
            settings.look.cameraLensDirt = 0.26f;
        } else {
            settings.look.cameraSmearStrength = 0;
            settings.look.cameraLensDirt = 0;
        }
    }
    const int focusTrial = BrowserFocusTrial();
    if (focusTrial >= 0) {
        if (opticalTrial < 0) app.options.view = View::Focus;
        if (focusTrial > 0) {
            settings.look.cameraFocusMode = focusTrial == 2 ? 1 : 2;
            settings.look.cameraFocusInverse = 0.5f;
            settings.look.cameraDefocus = 1;
            settings.look.cameraFocusRadius = 5;
            settings.look.cameraFocusSettle = 0.9f;
            settings.look.cameraFocusHunt = 0.65f;
            if (opticalTrial == 1) settings.look.cameraLut = "alpine";
            if (focusTrial == 3) {
                settings.look.aeStrength = 0;
                settings.look.sunRecovery = 0;
                settings.look.cameraShafts = 0;
                settings.look.cameraVeilingGlare = 0;
            }
        } else {
            settings.look.cameraFocusMode = 0;
        }
    }
    const int motionTrial = BrowserMotionTrial();
    if (motionTrial) {
        settings.look.cameraMotionBlur = 1;
        settings.look.cameraShutterMs = 33.3f;
        settings.look.cameraMotionSpan = 10;
        settings.look.cameraHandheld = motionTrial == 1 ? 0.65f : 0.0f;
        settings.look.cameraWalkSway = motionTrial == 1 ? 0.9f : 0.0f;
        settings.look.cameraHandheldRoll = motionTrial == 1 ? 0.5f : 0.0f;
    }
    const int compressionTrial = BrowserCompressionTrial();
    if (compressionTrial >= 0) {
        if (app.options.view == View::Spawn) app.options.view = View::Shore;
        if (compressionTrial > 0) {
            const bool strong = compressionTrial == 1;
            settings.look.cameraCodecStrength = strong ? 1.0f : 0.25f;
            settings.look.cameraCodecChroma = strong ? 0.9f : 0.45f;
            settings.look.cameraCodecBlocks = strong ? 0.65f : 0.2f;
            settings.look.cameraCodecRinging = strong ? 0.45f : 0.12f;
            settings.look.cameraCodecQuantize = strong ? 0.45f : 0.1f;
        } else {
            settings.look.cameraCodecStrength = 0;
        }
    }
    const int shaftPreview = BrowserShaftPreview();
    if (shaftPreview >= 0) {
        settings.look.cameraShafts = shaftPreview == 1 ? 0.22f : 0;
        app.options.view = View::Sun;
    }
#endif
#endif
    app.startupSettings = settings;
    const double landscapeStart = GetTime();
    app.landscape = std::make_unique<Landscape>(app.terrain,settings);
    TraceLog(LOG_INFO,"LANDSCAPE: complete initialization %.2f ms",(GetTime()-landscapeStart)*1000);
    if (!app.landscape->Ready()) {
        TraceLog(LOG_ERROR, "Landscape initialization failed");
        app.landscape.reset();
        CloseWindow();
        return 1;
    }
    app.cameraPipeline.emplace();
#if defined(CGAME_PUBLIC_BUILD)
    app.player = StartingPlayer(app.terrain,View::Spawn);
#else
    app.player = StartingPlayer(app.terrain,app.options.view == View::Sun ? View::Trees : app.options.view == View::Solar ? View::Shore : app.options.view);
    if (app.options.view == View::Sun || app.options.view == View::Solar) {
        const Vector3 sun = app.landscape->DirectionToSun();
        app.player.yaw = std::atan2(sun.x,-sun.z);
        app.player.pitch = std::asin(std::clamp(sun.y,-1.0f,1.0f))-(app.options.view == View::Sun ? 11.0f*DEG2RAD : 0.0f);
    }
#endif
#if defined(CGAME_DEV_UI)
    if (app.options.checkInspector || app.options.checkAdaptation || app.options.checkFocus || app.options.checkMotion || app.options.checkCompression || app.options.checkAudio) {
        const bool adaptation = app.options.checkAdaptation;
        const bool ok = app.options.checkAudio ? CheckAudio(app) :
                        app.options.checkCompression ? CameraPipeline::CheckCompression() :
                        app.options.checkMotion ? CameraPipeline::CheckShutter() && CheckHandheld() :
                        app.options.checkFocus ? CameraPipeline::CheckFocusMotor() && CheckFocusScene(app) :
                        adaptation ? CheckAdaptation(app) : CheckInspector(app);
        app.cameraPipeline.reset();
        app.landscape.reset();
        CloseWindow();
        std::printf("%s check %s\n",app.options.checkAudio ? "Audio" : app.options.checkCompression ? "Compression" : app.options.checkMotion ? "Motion" : app.options.checkFocus ? "Focus" : adaptation ? "Adaptation" : "Inspector",ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
#endif

#if defined(__EMSCRIPTEN__)
    // SetTargetFPS uses raylib's blocking wait. Let the browser drive rAF.
    app.audio.Initialize();
    emscripten_request_animation_frame_loop(RunBrowserFrame, &app);
#else
#if defined(CGAME_DEV_UI)
    if (app.options.audioSmoke) app.audio.Audition(0);
#endif
    SetExitKey(KEY_NULL); // Esc releases the mouse. Close the window or use Cmd+Q to quit.
    if (!app.options.uncapped) SetTargetFPS(kTargetFps);
    double previousFrame = GetTime();
    while (!app.done && !WindowShouldClose()) {
        const double now = GetTime();
        const float dt = now - previousFrame;
        previousFrame = now;
#if defined(CGAME_DEV_UI)
        UpdateInspector(app);
#endif
        UpdateNativeInput(app, dt);
        if (app.options.frameLimit == 0) {
            if (app.captured) app.audio.Initialize();
            bool audition = false;
#if defined(CGAME_DEV_UI)
            audition = app.inspector.open && IsWindowFocused();
#endif
            UpdateAudio(app,dt,audition);
        }
#if defined(CGAME_DEV_UI)
        if (app.options.audioSmoke) UpdateAudio(app,1.0f/30,true);
#endif
        DrawFrame(app, dt, now);
    }
    app.cameraPipeline.reset();
    app.landscape.reset();
    CloseWindow();
#endif
    return 0;
}
