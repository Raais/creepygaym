#pragma once

#include <raylib.h>
#include <string>

inline constexpr float historicalFocalLengthMm = 17.537014f;

struct CameraLook {
    float aeStrength = 0, aeReference = -2.8f;
    float aeDarkenLimit = 0.9f, aeBrightenLimit = 0.65f;
    float aeDarkenTime = 0.55f, aeBrightenTime = 0.85f;
    float sunRecovery = 0, sunAttackTime = 0.18f, sunReleaseTime = 0.7f;
    float cameraSmearStrength = 0, cameraSmearWidth = 1.5f, cameraSmearLength = 0.7f;
    float cameraLensDirt = 0;
    int cameraFocusMode = 0; // Off, manual, auto
    float cameraDefocus = 0, cameraFocusRadius = 4, cameraFocusInverse = 0;
    float cameraFocusSettle = 0.7f, cameraFocusHunt = 0.2f;
    float cameraHandheld = 0, cameraWalkSway = 0, cameraHandheldRoll = 0;
    float cameraMotionBlur = 0, cameraShutterMs = 16.7f, cameraMotionSpan = 4;
    float cameraCodecStrength = 0, cameraCodecChroma = 0, cameraCodecBlocks = 0;
    float cameraCodecRinging = 0, cameraCodecQuantize = 0;
    int cameraMode = 2;
    int cameraResolution = 0;
    int cameraHeadroom = 1;
    int cameraPoint = 0;
    float cameraExposure = 0;
    float cameraContrast = 1;
    float cameraLift = 0;
    float cameraMidtone = 1;
    float cameraShoulder = 0.58f;
    float cameraTemperature = 0;
    float cameraTint = 0;
    float cameraSaturation = 0.96f;
    float cameraVibrance = 0;
    float cameraHighlightChroma = 0.13f;
    float cameraGreenHue = 0;
    float cameraGreenSat = 0.78f;
    float cameraBlueHue = 0;
    float cameraBlueSat = 0.72f;
    float cameraGrade = 1;
    float cameraLutStrength = 1;
    std::string cameraLut = "none";
    float cameraSoftness = 0;
    float cameraSoftRadius = 1;
    float cameraSharpen = 0;
    float cameraBloom = 0;
    float cameraBloomThreshold = 0.72f;
    float cameraBloomRadius = 3;
    float cameraHalation = 0;
    float cameraHalationRadius = 4;
    float cameraVignette = 0;
    float cameraAberration = 0;
    int cameraGrainMode = 0;
    float cameraGrain = 0;
    float cameraGrainSize = 1;
    float cameraGrainChroma = 0;
    int cameraGrainFreeze = 0;
    float cameraDither = 0;
    float cameraToe = 0.28f;
    Vector3 cameraShadowBalance{0.49f,0.5f,0.54f};
    Vector3 cameraMidBalance{0.54f,0.52f,0.48f};
    Vector3 cameraHighlightBalance{0.5f,0.5f,0.5f};
    float cameraHalationThreshold = 0.65f;
    Vector3 cameraHalationTint{1,0.32f,0.12f};
    float cameraGrainCorrelation = 0.72f;
    float cameraGrainRate = 24;
    float cameraShafts = 0;
    float cameraShaftSpread = 0.65f;
    float cameraShaftDensity = 0.8f;
    Vector3 cameraShaftTint{1,0.91f,0.69f};
    float cameraVeilingGlare = 0;
};

struct EnvironmentLook : CameraLook {
    float forestLighting = 0.85f, forestSunGain = 2.5f, forestShadeGain = 0.754524767f;
    Vector3 forestSunTint{1,1,0.82f}, forestShadeTint{0.83f,0.99f,1};
    float ridgeMaterial = 0.821568072f, ridgeGreen = 1.5f, ridgeScree = 0.899623394f;
    Vector3 ridgeGreenTint{0.54f,0.66f,0.29f};
    float cloudOpacity = 0.607589304f, cloudThreshold = 0.307544619f, cloudScale = 1.54999995f, cloudHeading = -0.904022455f;
    Vector3 horizon{0.59f,0.76f,0.89f}, sky{0.10f,0.36f,0.78f}, zenith{0.055f,0.22f,0.62f};
    Vector3 haze{0.67f,0.77f,0.87f};
    float skySaturation = 1.06558311f, gradient = 1, sunDisc = 3, sunHalo = 2, sunHaloSize = 2.5f;
    float nearHaze = 0.915401876f, mountainHaze = 0.310602665f, foothillHaze = 0.290513396f;
    Vector3 meadow{1,1,1}, soil{1,1,1}, forest{0.607843161f,0.737254918f,0.639215708f}, grass{0.956862748f,1.0f,0.0f}, bark{1,1,1};
    float meadowBrightness = 1.09000003f, meadowSaturation = 1.02999997f, textureStrength = 0.800000012f, textureTile = 6.34091759f;
    float forestBrightness = 0.99000001f, grassBrightness = 1.60000002f, barkBrightness = 0.444391757f;
    float shadowStrength = 0.998186409f;
    Vector3 water{0.10f,0.34f,0.36f};
    float reflection = 1.10714281f, grazingTint = 0.304641008f, shoreWidth = 0.942857146f, shoreDampness = 0.400027901f;
    // Focal length uses a virtual 36 mm horizontal sensor.
    float focalLength = 23;
    float snowline = 0.145324156f, snowSoftness = 0.0982184634f;
    Vector3 massifRock{0.392156869f,0.384313732f,0.360784322f};
    float litterStrength = 0.118303575f, waterClarity = 0.839704216f, waterAbsorption = 2.09395933f;
    float importedSnow = 1.31181645f, importedRock = 1.53883004f;
    float plume = 0.875511527f, plumeLength = 0.978371501f;
};

struct EnvironmentShape {
    float forestSunInfluence = 0.565569222f, forestClusterVariation = 0.651785731f;
    int mountainMode = 2;
    float massifBase = 52.088913f, massifRotation = 13.9118242f, ridgeDepth = 2, ridgeOffset = 9.54241943f, ridgeRotation = 0, eastGeology = 0;
    float stoneDensity = 2, bankIrregularity = 1.39999998f;
    float westZ = 20.9681873f, westWidth = 0.986160755f;
    float eastYaw = 27.6060257f, eastX = -37.0535736f, eastZ = -11.0212059f, eastWidth = 1.60000002f, eastDepth = 1.60000002f;
    float rearYaw = -89.196434f, rearX = 0, rearZ = 0, rearWidth = 1.60000002f, rearDepth = 1.60000002f;
    float leftYaw = 30.8705311f, leftX = 0, leftZ = 0, leftWidth = 1, leftDepth = 1, leftRise = 1;
    float rightYaw = 133, rightX = 0, rightZ = 0, rightWidth = 1.18212891f, rightDepth = 1, rightRise = 1;
    float southYaw = -80.1729889f, southX = -142.410721f, southZ = -82.993866f, southWidth = 0.5f, southDepth = 1.60000002f, southRise = 0.623883903f;
    float relief = 0.967936218f, hill = 0.418178022f, westHill = 1.40438986f, eastHill = 1.39564729f, rearShelf = 0.683919311f;
    float hillWidth = 0.817354918f, undulation = 2.5f, terrainDetail = 0.701613665f, skirtHeight = 2;
    float mountainHeight = 2.5999999f, mountainWidth = 2.6500001f, mountainDepth = 1.2386719f;
    float mountainDistance = 1.45000005f, mountainOffset = 150, shoulders = 1.16525292f, peakSharpness = 1.30948663f;
    float folds = 0.590936601f, gullies = 2.21749449f, snowCoverage = 1.60000002f, rockExposure = 0.189634487f, mountainShadow = 2;
    Vector3 snowLight{0.976f,0.980f,0.959f}, snowShade{0.0f,0.192156866f,0.70588237f};
    float foothillHeight = 0.795837939f, foothillWidth = 0.829241097f, foothillDistance = 1.17401648f;
    float westRidge = 0.830915153f, eastRidge = 0.752883196f, rearRidge = 0.584077358f, roughness = 1.73490977f;
    Vector3 rock{0.411764711f,0.411764711f,0.403921574f};
    float trees = 2.0999999f, treeHeight = 0.931999981f, treeWidth = 0.884207606f, treeVariation = 0.675223172f;
    float rearTrees = 2, sideTrees = 0.928850472f, clearing = 1.01999998f, clusters = 0.883314729f, detailedTrees = 1.13797426f;
    float grass = 2.5f, grassHeight = 1.60385501f, grassWidth = 2.19380569f, grassVariation = 1.09616351f, grassClusters = 1.64999998f;
    int forestSeed = 31414, grassSeed = 7023;
    float sunElevation = 33, sunAzimuth = 150, sunIntensity = 1.00399923f, ambientIntensity = 1.02492559f;
    Vector3 sunlight{0.90f,0.84f,0.58f}, ambient{0.52f,0.61f,0.77f};
    float shadowWidth = 0.400000006f, shadowSoftness = 0.633844852f, contactShadow = 1.09595883f;
    float lakeX = 59, lakeZ = 30, basinDepth = 4.75250673f;
};

inline EnvironmentLook StylizedV1Look() {
    EnvironmentLook value;
    value.cameraMode = 5;
    value.cameraResolution = 3;
    value.cameraPoint = 1;
    value.cameraExposure = 0.870163918f;
    value.cameraContrast = 0.709300578f;
    value.cameraLift = 0.00499999989f;
    value.cameraMidtone = 0.79055059f;
    value.cameraTemperature = -0.738653302f;
    value.cameraSaturation = 0.820535779f;
    value.cameraHighlightChroma = 0.224097848f;
    value.cameraGreenSat = 0.699999988f;
    value.cameraBlueSat = 0.639999986f;
    value.cameraGrade = 0.998186409f;
    value.cameraSharpen = 0.349999994f;
    value.cameraBloom = 0.139983267f;
    value.cameraBloomThreshold = 0.723284066f;
    value.cameraHalation = 0.0900000036f;
    value.cameraVignette = 0.100000001f;
    value.cameraAberration = 2.0f;
    value.cameraGrainMode = 1;
    value.cameraGrain = 0.0270000007f;
    value.cameraToe = 0.237862721f;
    value.cameraShafts = 0.0291178375f;
    value.cameraShaftSpread = 0.485430628f;
    value.cameraShaftDensity = 0.874348998f;
    value.cameraVeilingGlare = 0.150000006f;
    return value;
}

inline EnvironmentShape PhotorealV1Shape() {
    EnvironmentShape value;
    value.snowShade = {0.125490203f,0.219607845f,0.494117647f};
    value.sunIntensity = 1.26125371f;
    value.ambientIntensity = 1.08221722f;
    value.shadowSoftness = 0.100000001f;
    return value;
}

inline EnvironmentLook PhotorealV1Look() {
    EnvironmentLook value = StylizedV1Look();
    value.forest = {0.372549027f,0.478431374f,0.223529413f};
    value.grass = {1.0f,0.886274517f,0.0f};
    value.shadowStrength = 1.5f;
    value.skySaturation = 0.880910516f;
    value.gradient = 0.400000006f;
    value.nearHaze = 1.67243302f;
    value.horizon = {0.525490224f,0.678431392f,0.956862748f};
    value.sky = {0.203921571f,0.325490206f,0.603921592f};
    value.zenith = {0.0f,0.305882365f,1.0f};
    value.meadowBrightness = 1.20186019f;
    value.meadow = {0.458823532f,0.411764711f,0.203921571f};
    value.shoreWidth = 1.21316957f;
    value.shoreDampness = 1.62463725f;
    value.forestSunTint = {0.941176474f,0.819607854f,0.384313732f};
    value.forestShadeTint = {0.0666666701f,0.0666666701f,0.0509803928f};
    value.cameraExposure = 1.08444929f;
    value.cameraContrast = 0.810528278f;
    value.cameraLift = 0.0047209817f;
    value.cameraMidtone = 1.27652526f;
    value.cameraShoulder = 0.949857235f;
    value.cameraTemperature = -0.765252948f;
    value.cameraTint = -0.511160731f;
    value.cameraSaturation = 0.76287204f;
    value.cameraVibrance = -0.0773065612f;
    value.cameraHighlightChroma = 0.0f;
    value.cameraGreenHue = -11.1216507f;
    value.cameraGreenSat = 0.677641392f;
    value.cameraBlueHue = -1.86662972f;
    value.cameraBlueSat = 0.705636144f;
    value.cameraBloom = 0.138999999f;
    value.cameraVignette = 0.240569219f;
    value.cameraGrain = 0.0306966156f;
    value.cameraGrainFreeze = 1;
    value.cameraToe = 0.207124263f;
    return value;
}

inline EnvironmentLook Photoreal2Look() {
    EnvironmentLook value = PhotorealV1Look();
    value.cameraGreenSat = 0.64f;
    value.cameraBlueSat = 0.89f;
    value.aeStrength = 0.570638001f;
    value.aeReference = -3.06184912f;
    value.aeDarkenLimit = 2.0f;
    value.aeBrightenLimit = 2.0f;
    value.aeDarkenTime = 0.550000012f;
    value.aeBrightenTime = 0.850000024f;
    value.sunRecovery = 0.0327455364f;
    value.sunAttackTime = 0.440562218f;
    value.sunReleaseTime = 0.556208134f;
    return value;
}

inline EnvironmentLook PhotorealV4Look() {
    EnvironmentLook value = Photoreal2Look();
    value.cameraSmearStrength = 0.22928293f;
    value.cameraSmearWidth = 2.58705378f;
    value.cameraSmearLength = 0.506640613f;
    value.cameraLensDirt = 0.0078357514f;
    value.cameraFocusMode = 2;
    value.cameraDefocus = 0.691127241f;
    value.cameraFocusRadius = 1.0f;
    value.cameraFocusInverse = 0.0f;
    value.cameraFocusSettle = 1.48060822f;
    value.cameraFocusHunt = 0.48679316f;
    return value;
}

inline EnvironmentLook PhotorealV5Look() {
    EnvironmentLook value = PhotorealV4Look();
    value.cameraLensDirt = 0.0320870541f;
    value.cameraHandheld = 0.195242763f;
    value.cameraWalkSway = 1.93656993f;
    value.cameraHandheldRoll = 0.115931928f;
    value.cameraMotionBlur = 0.187779024f;
    value.cameraShutterMs = 46.0439453f;
    value.cameraMotionSpan = 5.23191071f;
    return value;
}

inline EnvironmentLook PhotorealV6Look() {
    EnvironmentLook value = PhotorealV5Look();
    value.cameraLensDirt = 0.0348074771f;
    value.cameraCodecStrength = 1.0f;
    value.cameraCodecChroma = 1.0f;
    value.cameraCodecBlocks = 0.520321786f;
    value.cameraCodecRinging = 1.0f;
    value.cameraCodecQuantize = 0.498465389f;
    return value;
}

inline EnvironmentLook PhotorealV7Look() {
    EnvironmentLook value = PhotorealV6Look();
    value.cameraResolution = 2;
    return value;
}

struct EnvironmentSettings {
    EnvironmentShape shape = PhotorealV1Shape();
    EnvironmentLook look = PhotorealV7Look();
};

inline EnvironmentSettings StylizedV1() {
    return {EnvironmentShape{},StylizedV1Look()};
}
