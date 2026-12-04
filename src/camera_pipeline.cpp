#include "camera_pipeline.h"

#include "landscape.h"

#include <rlgl.h>
#include <raymath.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
EM_JS(int, EnableColorBufferFloat, (), {
    return !!GL.currentContext?.GLctx.getExtension("EXT_color_buffer_float");
});
#endif

RenderTexture2D LoadCameraTarget(int width, int height, bool halfFloat, bool sampleDepth) {
    if (!halfFloat && !sampleDepth) {
        auto target = LoadRenderTexture(width, height);
        if (!IsRenderTextureValid(target) || !rlFramebufferComplete(target.id)) {
            if (target.id) UnloadRenderTexture(target);
            return {};
        }
        return target;
    }
#if defined(__EMSCRIPTEN__)
    if (halfFloat && !EnableColorBufferFloat()) return {};
#endif
    RenderTexture2D target{};
    target.id = rlLoadFramebuffer();
    if (!target.id) return {};
    rlEnableFramebuffer(target.id);
    const int format = halfFloat ? PIXELFORMAT_UNCOMPRESSED_R16G16B16A16 : PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
    target.texture = {rlLoadTexture(nullptr,width,height,format,1),width,height,1,format};
    target.depth = {rlLoadTextureDepth(width,height,!sampleDepth),width,height,1,19};
    if (target.texture.id)
        rlFramebufferAttach(target.id,target.texture.id,RL_ATTACHMENT_COLOR_CHANNEL0,RL_ATTACHMENT_TEXTURE2D,0);
    if (target.depth.id)
        rlFramebufferAttach(target.id,target.depth.id,RL_ATTACHMENT_DEPTH,sampleDepth ? RL_ATTACHMENT_TEXTURE2D : RL_ATTACHMENT_RENDERBUFFER,0);
    const bool complete = target.texture.id && target.depth.id && rlFramebufferComplete(target.id);
    rlDisableFramebuffer();
    if (complete) return target;
    UnloadRenderTexture(target);
    return {};
}

namespace {

#if defined(__EMSCRIPTEN__)
constexpr auto version = "#version 300 es\nprecision highp float;\nprecision highp int;\n";
#else
constexpr auto version = "#version 330\n";
#endif

constexpr char scatterFragment[] = R"(
in vec2 fragTexCoord;
out vec4 pixel;
uniform sampler2D texture0;
uniform vec4 sun;
uniform vec2 scatterSettings;

void main() {
    vec2 offset = sun.xy-fragTexCoord;
    float openness = 0.0;
    float weights = 0.0;
    for (int i=0;i<10;++i) {
        float fraction = (float(i)+0.5)/10.0;
        vec2 uv = fragTexCoord+offset*(fraction*scatterSettings.x);
        float weight = exp(-fraction*scatterSettings.y);
        openness += step(1.0,texture(texture0,uv).r)*weight;
        weights += weight;
    }
    // Keep only partially occluded radial paths, under a broad sun envelope.
    float open = openness/weights;
    float rays = open*(1.0-smoothstep(0.65,1.0,open));
    float envelope = exp(-2.5*dot(offset,offset));
    pixel = vec4(vec3(rays*envelope),1.0);
}
)";

constexpr char meterFragment[] = R"(
out vec4 pixel;
uniform highp sampler2D texture0;
uniform highp sampler2D historyMap;
uniform highp sampler2D sunDepth;
uniform vec4 limits; // strength, reference, maximum darken, maximum brighten
uniform vec4 timeConstants;
uniform vec4 sun; // UV, angle envelope, depth available
uniform vec2 clockState; // dt, history valid

vec3 linearSample(vec3 v) {
    v = max(v,0.0);
    return mix(v/12.92,pow((v+0.055)/1.055,vec3(2.4)),step(vec3(0.04045),v));
}
float unpackWord(vec2 value) {
    return dot(floor(value*255.0+0.5),vec2(256,1));
}
vec2 packWord(float code) {
    return vec2(floor(code/256.0),mod(code,256.0))/255.0;
}
float approach(float current,float target,float tau) {
    float value = mix(current,target,1.0-exp(-clockState.x/tau));
    return clockState.x > 0.0 && abs(value-target)<0.004 ? target : value;
}
void main() {
    ivec2 size = textureSize(texture0,0);
    float total = 0.0;
    float weights = 0.0;
    if (limits.x > 0.0) {
        for (int y=0;y<9;++y) for (int x=0;x<16;++x) {
            vec2 uv = (vec2(x,y)+0.5)/vec2(16,9);
            vec2 centered = (uv-0.5)*vec2(2.0*float(size.x)/float(size.y),2.0);
            float weight = 0.25+0.75*exp(-2.0*dot(centered,centered));
            vec3 rgb = texelFetch(texture0,ivec2(uv*vec2(size)),0).rgb;
            float lum = dot(linearSample(rgb),vec3(0.2126,0.7152,0.0722));
            total += weight*clamp(log2(max(lum,0.0001)),-8.0,2.0);
            weights += weight;
        }
    }
    float difference = limits.y-total/max(weights,1.0);
    float target = clamp(limits.x*sign(difference)*max(abs(difference)-0.09,0.0),-limits.z,limits.w);
    vec4 previous = texelFetch(historyMap,ivec2(0),0);
    float ev = clockState.y > 0.0 ? (unpackWord(previous.rg)-32768.0)*2.0/32767.0 : 0.0;
    float overload = clockState.y > 0.0 ? unpackWord(previous.ba)/65535.0 : 0.0;
    float visible = 0.0;
    if (sun.z > 0.0 && sun.w > 0.0) {
        ivec2 depthSize = textureSize(sunDepth,0);
        ivec2 center = ivec2(sun.xy*vec2(depthSize));
        const ivec2 offsets[5] = ivec2[5](ivec2(0),ivec2(2,0),ivec2(-2,0),ivec2(0,2),ivec2(0,-2));
        for (int i=0;i<5;++i) {
            ivec2 p = center+offsets[i];
            if (all(greaterThanEqual(p,ivec2(0))) && all(lessThan(p,depthSize)))
                visible += step(1.0,texelFetch(sunDepth,p,0).r)*0.2;
        }
    }
    ev = limits.x > 0.0 ? approach(ev,target,target<ev ? timeConstants.x : timeConstants.y) : 0.0;
    float solar = sun.z*visible;
    overload = sun.w < 0.0 ? 0.0 : approach(overload,solar,solar>overload ? timeConstants.z : timeConstants.w);
    float evCode = floor(clamp(ev,-2.0,2.0)*16383.5+32768.5);
    float glareCode = floor(clamp(overload,0.0,1.0)*65535.0+0.5);
    pixel = vec4(packWord(evCode),packWord(glareCode));
}
)";

constexpr char fragment[] = R"(
in vec2 fragTexCoord;
out vec4 pixel;
uniform sampler2D texture0;
uniform vec2 texel;
uniform int mode;
uniform int outputP3;
uniform float exposure;
uniform highp sampler2D adaptationMap;
uniform vec2 adaptation; // active, broad veil amount
uniform int phase;
uniform vec4 grade[7];
uniform vec4 optics[4];
uniform vec4 grain;
uniform sampler2D colorLut;
uniform float lutSize;
uniform float lutStrength;
uniform sampler2D shaftMap;
uniform vec4 projectedSun;
uniform vec3 scatteringTint;

vec3 decode(vec3 value) {
    value = max(vec3(0.0), value);
    return mix(value/12.92,pow((value+0.055)/1.055,vec3(2.4)),step(vec3(0.04045),value));
}

vec3 encode(vec3 value) {
    value = max(vec3(0.0),value);
    return mix(value*12.92,1.055*pow(value,vec3(1.0/2.4))-0.055,step(vec3(0.0031308),value));
}

float luma(vec3 color) {
    return dot(color,vec3(0.2126,0.7152,0.0722));
}

float noise(uvec2 p, uint seed) {
    uint h = p.x*1664525u + p.y*1013904223u + seed*2246822519u;
    h = (h ^ (h >> 16u))*2246822519u;
    h = (h ^ (h >> 13u))*3266489917u;
    return float((h ^ (h >> 16u)) & 65535u)/65535.0;
}

void main() {
    vec2 uv = fragTexCoord;
    vec3 sampleColor = texture(texture0,uv).rgb;
    if (mode == 1) {
        pixel = vec4(sampleColor,1.0);
        return;
    }
    vec3 color = decode(sampleColor);
    vec2 edge = (uv-0.5)*2.0;
    if (optics[2].x > 0.0) {
        vec2 offset = edge*dot(edge,edge)*texel*optics[2].x*0.5;
        color.r = decode(texture(texture0,uv+offset).rgb).r;
        color.b = decode(texture(texture0,uv-offset).rgb).b;
    }
    if (optics[0].x > 0.0 || optics[0].z > 0.0) {
        vec2 d = texel*optics[0].y;
        vec3 surround = 0.25*(decode(texture(texture0,uv+vec2(d.x,d.y)).rgb)
                             +decode(texture(texture0,uv+vec2(-d.x,d.y)).rgb)
                             +decode(texture(texture0,uv+vec2(d.x,-d.y)).rgb)
                             +decode(texture(texture0,uv-d).rgb));
        color = max(vec3(0.0),mix(color,surround,optics[0].x)+(color-surround)*optics[0].z);
    }
    if (optics[0].w > 0.0 || optics[1].z > 0.0) {
        float centerLight = luma(decode(sampleColor));
        float spill = 0.0;
        for (int i=0;i<4;++i) {
            vec2 direction = vec2(i==0 ? 1.0 : i==1 ? -1.0 : 0.0,
                                  i==2 ? 1.0 : i==3 ? -1.0 : 0.0);
            vec3 halo = vec3(0.0);
            if (optics[0].w > 0.0) {
                halo = decode(texture(texture0,uv+direction*texel*optics[1].y).rgb);
                color += halo*(0.25*optics[0].w*smoothstep(optics[1].x,optics[1].x+0.3,luma(halo)));
            }
            if (optics[1].z > 0.0) {
                float neighbor = (optics[0].w > 0.0 && optics[1].y == optics[1].w) ? luma(halo) :
                    luma(decode(texture(texture0,uv+direction*texel*optics[1].w).rgb));
                spill += smoothstep(optics[3].w,optics[3].w+0.35,neighbor)*
                         smoothstep(0.025,0.38,neighbor-centerLight);
            }
        }
        color += optics[3].rgb*(spill*0.25*optics[1].z)*
                 (1.0-smoothstep(optics[3].w*0.65,optics[3].w,centerLight));
    }
    if (projectedSun.z > 0.0)
        color += scatteringTint*texture(shaftMap,uv).r*projectedSun.z;
    if (projectedSun.w > 0.0) {
        vec2 offset = (uv-projectedSun.xy)*vec2(1.78,1.0);
        color += vec3(1.0,0.96,0.85)*projectedSun.w*exp(-12.0*dot(offset,offset));
    }
    if (adaptation.x > 0.0) {
        vec4 bytes = floor(texelFetch(adaptationMap,ivec2(0),0)*255.0+0.5);
        float correction = (dot(bytes.rg,vec2(256,1))-32768.0)*2.0/32767.0;
        float overload = dot(bytes.ba,vec2(256,1))/65535.0;
        color *= exp2(exposure+correction);
        color += vec3(1.0,0.96,0.90)*(overload*adaptation.y);
    } else {
        color *= exp2(exposure);
    }
    float luminance = luma(color);
    if (mode >= 2) {
        vec3 ungraded = color;
        color *= vec3(1.0+0.09*grade[1].x,1.0+0.06*grade[1].y,1.0-0.09*grade[1].x);
        color = max(vec3(0.0),color);
        float y = luma(color);
        // Bound contrast in the highlights so extended snow does not expand again.
        float toned = 0.18*pow(min(y,0.45)/0.18,grade[0].x)+max(0.0,y-0.45);
        toned += y*(grade[0].z-1.0)*exp(-4.0*y);
        toned += y*grade[3].z*exp(-14.0*y)+grade[0].y;
        color *= toned/max(y,0.00001);
        color += vec3(grade[0].y)*(1.0-smoothstep(0.0,0.00001,y));
        float shadow = 1.0-smoothstep(0.02,0.24,y);
        float high = smoothstep(0.30,0.90,y);
        vec3 balance = mix(grade[5].rgb,grade[4].rgb,shadow);
        balance = mix(balance,grade[6].rgb,high);
        color *= 1.0+0.6*(balance-0.5);
        y = luma(color);
        float green = smoothstep(0.0,0.18,color.g-color.b)*(1.0-smoothstep(0.04,0.2,color.r-color.g));
        float blue = smoothstep(0.0,0.20,color.b-color.r);
        float angle = radians(green*grade[2].x+blue*grade[2].z);
        vec3 axis = vec3(0.577350269);
        vec3 chroma = color-vec3(y);
        vec3 rotated = chroma*cos(angle)+cross(axis,chroma)*sin(angle)+axis*dot(axis,chroma)*(1.0-cos(angle));
        rotated -= vec3(luma(rotated));
        float chromaRange = max(max(color.r,color.g),color.b)-min(min(color.r,color.g),color.b);
        float sat = grade[1].z + grade[1].w*(1.0-smoothstep(0.04,0.45,chromaRange));
        sat *= mix(1.0,grade[2].y,green)*mix(1.0,grade[2].w,blue);
        sat *= 1.0-grade[3].x*smoothstep(0.48,1.0,y);
        color = vec3(y)+rotated*sat;
        float knee = grade[0].w;
        float roll = max(0.0,y-knee);
        float mapped = min(y,knee)+roll/(1.0+roll/(1.0-knee));
        color *= mapped/max(y,0.00001);
        color = mix(ungraded,color,grade[3].y);
    }
    color *= 1.0-optics[2].y*smoothstep(0.40,1.65,dot(edge,edge));
    if (lutSize > 1.0 && lutStrength > 0.0) {
        vec3 p = clamp(encode(color),0.0,1.0)*(lutSize-1.0);
        float first = floor(p.b);
        float second = min(first+1.0,lutSize-1.0);
        vec2 scale = vec2(lutSize*lutSize,lutSize);
        vec3 a = texture(colorLut,(vec2(first*lutSize+p.r,p.g)+0.5)/scale).rgb;
        vec3 b = texture(colorLut,(vec2(second*lutSize+p.r,p.g)+0.5)/scale).rgb;
        color = mix(color,decode(mix(a,b,fract(p.b))),lutStrength);
    }
    if (outputP3 != 0) {
        color = mat3(0.822462,0.033194,0.017083,
                     0.177538,0.966806,0.072397,
                     0.0,0.0,0.910520)*color;
    }
    // Compress along the chroma ray around destination luminance.
    float neutral = clamp(outputP3 != 0 ? dot(color,vec3(0.228975,0.691739,0.079286)) : luma(color),0.0,1.0);
    vec3 delta = color-vec3(neutral);
    float upper = max(max(delta.r,delta.g),delta.b);
    float lower = -min(min(delta.r,delta.g),delta.b);
    float compression = min(1.0,min((1.0-neutral)/max(upper,0.00001),neutral/max(lower,0.00001)));
    vec3 encoded = encode(vec3(neutral)+delta*compression);
    if (grain.x > 0.0 && grain.y > 0.0) {
        uvec2 cell = uvec2(uv/texel/grain.z);
        float n = noise(cell,uint(phase))-0.5;
        if (grain.x < 1.5 && grade[3].w > 0.0) {
            vec2 p = uv/texel/grain.z + vec2(0.39,0.27);
            uvec2 q = uvec2(p);
            vec2 f = smoothstep(0.0,1.0,fract(p));
            float correlated = mix(mix(noise(q,uint(phase)),noise(q+uvec2(1,0),uint(phase)),f.x),
                mix(noise(q+uvec2(0,1),uint(phase)),noise(q+uvec2(1,1),uint(phase)),f.x),f.y);
            n = mix(n,(correlated-0.5)*1.35,grade[3].w);
        }
        float amount = grain.x > 1.5 ? 1.0-smoothstep(0.04,0.50,luminance) :
                                      smoothstep(0.005,0.12,luminance)*(1.0-smoothstep(0.28,0.94,luminance));
        vec3 chroma = vec3(noise(cell,uint(phase)+3u),noise(cell,uint(phase)+5u),
                           noise(cell,uint(phase)+7u))-0.5;
        encoded += mix(vec3(n),chroma,grain.w)*(amount*grain.y);
    }
    if (optics[2].z > 0.0)
        encoded += (noise(uvec2(gl_FragCoord.xy),17u)-0.5)*(optics[2].z/255.0);
    if (grade[4].w > 0.0 && (upper > 1.0-neutral+0.001 || lower > neutral+0.001)) {
        float stripes = step(4.0,mod(gl_FragCoord.x+gl_FragCoord.y,9.0));
        encoded = mix(encoded,vec3(1.0,0.12,0.08),0.32+0.46*stripes);
    }
    pixel = vec4(encoded,1.0);
}
)";

} // namespace

CameraPipeline::~CameraPipeline() {
    for (auto& target : history) if (target.id) UnloadRenderTexture(target);
    if (meter.id && meter.id != rlGetShaderIdDefault()) UnloadShader(meter);
    if (scene.id) UnloadRenderTexture(scene);
    if (lut.id) UnloadTexture(lut);
    if (shafts.id) UnloadRenderTexture(shafts);
    if (scatter.id && scatter.id != rlGetShaderIdDefault()) UnloadShader(scatter);
    if (composite.id && composite.id != rlGetShaderIdDefault()) UnloadShader(composite);
}

void CameraPipeline::UpdateAdaptation(const EnvironmentLook& look, Vector3 sun, float dt) {
    if (!meterAttempted) {
        meterAttempted = true;
        meter = LoadShaderFromMemory(nullptr,(std::string(version)+meterFragment).c_str());
        if (meter.id && meter.id != rlGetShaderIdDefault()) {
            constexpr const char* names[]{"historyMap","sunDepth","limits","timeConstants","sun","clockState"};
            for (int i=0;i<6;++i) meterUniforms[i] = GetShaderLocation(meter,names[i]);
            for (auto& target : history) {
                target = LoadCameraTarget(1,1,false);
                if (!target.id) break;
                SetTextureFilter(target.texture,TEXTURE_FILTER_POINT);
                BeginTextureMode(target);
                ClearBackground({128,0,0,0});
                EndTextureMode();
            }
        }
        if (!history[1].id) {
            if (history[0].id) UnloadRenderTexture(history[0]);
            history[0] = {};
            TraceLog(LOG_WARNING,"CAMERA: exposure meter unavailable, using fixed exposure");
        }
    }
    if (!history[1].id) return;

    // A suspended frame discards history rather than integrating the stall.
    const bool validTime = std::isfinite(dt) && dt >= 0 && dt <= 0.25f;
    const Vector2 clock{validTime && meterValid ? std::min(dt,0.1f) : 0.0f,
                        validTime && meterValid ? 1.0f : 0.0f};
    const Vector4 limits{look.aeStrength,look.aeReference,look.aeDarkenLimit,look.aeBrightenLimit};
    const Vector4 times{look.aeDarkenTime,look.aeBrightenTime,look.sunAttackTime,look.sunReleaseTime};
    const Vector4 visibility{sun.x,sun.y,look.sunRecovery > 0 ? sun.z : 0,look.sunRecovery <= 0 ? -1.0f : (effectiveDepth ? 1.0f : 0.0f)};
    SetShaderValue(meter,meterUniforms[2],&limits,SHADER_UNIFORM_VEC4);
    SetShaderValue(meter,meterUniforms[3],&times,SHADER_UNIFORM_VEC4);
    SetShaderValue(meter,meterUniforms[4],&visibility,SHADER_UNIFORM_VEC4);
    SetShaderValue(meter,meterUniforms[5],&clock,SHADER_UNIFORM_VEC2);
    BeginTextureMode(history[1-historyIndex]);
    BeginShaderMode(meter);
    SetShaderValueTexture(meter,meterUniforms[0],history[historyIndex].texture);
    SetShaderValueTexture(meter,meterUniforms[1],effectiveDepth ? scene.depth : scene.texture);
    rlDisableColorBlend();
    DrawTexturePro(scene.texture,{0,0,1,1},{0,0,1,1},{},0,WHITE);
    EndShaderMode(); // Flush the pixel before restoring alpha blending.
    rlEnableColorBlend();
    EndTextureMode();
    historyIndex = 1-historyIndex;
    meterActive = meterValid = true;
}

#if defined(CGAME_DEV_UI)
Vector2 CameraPipeline::ReadAdaptation() const {
    if (!meterActive) return {};
    rlDrawRenderBatchActive();
    const Image image = LoadImageFromTexture(history[historyIndex].texture);
    if (!IsImageValid(image)) return {};
    const Color p = GetImageColor(image,0,0);
    UnloadImage(image);
    return {(p.r*256+p.g-32768)*2.0f/32767,(p.b*256+p.a)/65535.0f};
}
bool CameraPipeline::CheckAdaptationMeter() {
    CameraPipeline pipeline;
    pipeline.scene = LoadCameraTarget(32,18,false);
    if (!pipeline.scene.id) return false;
    EnvironmentLook look;
    look.aeStrength = 0.5f;
    look.aeReference = -2;
    look.aeDarkenLimit = 2;
    look.aeBrightenLimit = 2;
    look.aeDarkenTime = 0.5f;
    look.aeBrightenTime = 0.5f;
    const auto fill = [&](Color color) {
        BeginTextureMode(pipeline.scene);
        ClearBackground(color);
        EndTextureMode();
    };
    bool ok = true;
    for (int rate : {20,30,60}) {
        for (Color color : {WHITE,BLACK}) {
            fill(color);
            const float target = color.r ? -0.955f : 2.0f;
            pipeline.ResetAdaptation();
            pipeline.UpdateAdaptation(look,{},0);
            ok = ok && pipeline.ReadAdaptation().x == 0;
            float previous = 0;
            for (int i=1;i<=rate*3/2;++i) {
                pipeline.UpdateAdaptation(look,{},1.0f/rate);
                if (i%5 != 0 && i!=rate*3/2) continue;
                const float state = pipeline.ReadAdaptation().x;
                const float expected = target*(1-std::exp(-2.0f*i/rate));
                ok = ok && std::abs(state-expected)<0.006f &&
                     std::abs(state)>=std::abs(previous) && std::abs(state)<=std::abs(target);
                if (i==rate*3/2) TraceLog(LOG_INFO,"ADAPT step rate=%d rgb=%d state=%.5f expected=%.5f",rate,color.r,state,expected);
                previous = state;
            }
            pipeline.UpdateAdaptation(look,{},0.4f);
            ok = ok && pipeline.ReadAdaptation().x == 0;
        }
    }

    float centerResponse = 0;
    for (bool brightCenter : {true,false}) {
        fill(BLACK);
        BeginTextureMode(pipeline.scene);
        DrawRectangle(brightCenter ? 8 : 0,4,16,10,WHITE);
        EndTextureMode();
        pipeline.ResetAdaptation();
        for (int i=0;i<75;++i) pipeline.UpdateAdaptation(look,{},i%2 ? 0.045f : 0.023f);
        const float state = pipeline.ReadAdaptation().x;
        TraceLog(LOG_INFO,"ADAPT brightCenter=%d correction=%.5f",brightCenter,state);
        if (brightCenter) centerResponse = state;
        else ok = ok && state > centerResponse+0.2f;
    }
    TraceLog(ok ? LOG_INFO : LOG_ERROR,"ADAPT synthetic meter, packing and step response %s",ok ? "PASS" : "FAIL");
    return ok;
}

#endif

void CameraPipeline::DrawWorld(Landscape& landscape, Camera3D camera,
                               const CameraSettings& settings, const EnvironmentLook& look, bool displayP3, int frame, float dt, bool suppressAdaptation) {
    meterActive = false;
    active = settings.mode != CameraLookMode::Raw;
    if (active && !shaderAttempted) {
        shaderAttempted = true;
        composite = LoadShaderFromMemory(nullptr,(std::string(version)+fragment).c_str());
        constexpr const char* names[]{"mode","outputP3","texel","exposure","phase","grade","optics","grain","colorLut","lutSize","lutStrength","shaftMap","projectedSun","scatteringTint","adaptationMap","adaptation"};
        for (int i=0;i<16;++i) uniforms[i] = GetShaderLocation(composite,names[i]);
        if (composite.id == rlGetShaderIdDefault())
            TraceLog(LOG_WARNING,"CAMERA: shader unavailable, using direct legacy output");
    }
    active = active && composite.id && composite.id != rlGetShaderIdDefault();
    const bool effects = settings.mode != CameraLookMode::Identity;
    const bool temporal = effects && !suppressAdaptation && (look.aeStrength > 0 || look.sunRecovery > 0);
    if (!active || !temporal) meterValid = false;
    const bool wantShafts = effects && look.cameraShafts > 0;
    if (active && wantShafts && !shaftAttempted) {
        shaftAttempted = true;
        scatter = LoadShaderFromMemory(nullptr,(std::string(version)+scatterFragment).c_str());
        if (scatter.id && scatter.id != rlGetShaderIdDefault()) {
            scatterSun = GetShaderLocation(scatter,"sun");
            scatterSettings = GetShaderLocation(scatter,"scatterSettings");
            shafts = LoadCameraTarget(240,135,false);
            if (shafts.id) SetTextureFilter(shafts.texture,TEXTURE_FILTER_BILINEAR);
        }
    }
    const bool drawShafts = wantShafts && shafts.id;
    const bool needDepth = drawShafts || (effects && look.sunRecovery > 0);
    if (active && (settings.width != requestedWidth || settings.halfFloat != requestedHalfFloat ||
                   needDepth != requestedDepth)) {
        meterValid = false;
        requestedWidth = settings.width;
        requestedHalfFloat = settings.halfFloat;
        requestedDepth = needDepth;
        const int height = settings.width*9/16;
        bool half = requestedHalfFloat;
        bool depth = requestedDepth;
        RenderTexture2D next = LoadCameraTarget(settings.width,height,half,depth);
        if (!IsRenderTextureValid(next) && depth) {
            depth = false;
            next = LoadCameraTarget(settings.width,height,half);
        }
        if (!IsRenderTextureValid(next) && half) {
            half = false;
            depth = requestedDepth;
            next = LoadCameraTarget(settings.width,height,false,depth);
            if (!IsRenderTextureValid(next) && depth) {
                depth = false;
                next = LoadCameraTarget(settings.width,height,false);
            }
        }
        if (half && !landscape.SetReflectionHeadroom(true)) {
            if (next.id) UnloadRenderTexture(next);
            half = false;
            next = LoadCameraTarget(settings.width,height,false,depth);
        }
        if (requestedDepth && !depth)
            TraceLog(LOG_WARNING,"CAMERA: depth texture unavailable, sun visibility effects disabled");
        if (IsRenderTextureValid(next)) {
            if (scene.id) UnloadRenderTexture(scene);
            scene = next;
            SetTextureWrap(scene.texture,TEXTURE_WRAP_CLAMP);
            previousFilter = -1;
            effectiveHalfFloat = half;
            effectiveDepth = depth;
        } else {
            TraceLog(LOG_WARNING,"CAMERA: scene allocation failed");
        }
        TraceLog(LOG_INFO,"CAMERA: requested %s at %dx%d, effective %s at %dx%d",
                 requestedHalfFloat ? "RGBA16F" : "RGBA8",requestedWidth,height,
                 !scene.id ? "direct" : effectiveHalfFloat ? "RGBA16F" : "RGBA8",
                 scene.texture.width,scene.texture.height);
    }
    active = active && scene.id;
    if (!landscape.SetReflectionHeadroom(active && effectiveHalfFloat)) {
        TraceLog(LOG_WARNING,"CAMERA: reflection allocation failed");
    }
    landscape.RenderReflection(camera);
    shaftsVisible = false;
    if (active) {
        if (settings.mode != CameraLookMode::Identity) UpdateLut(look.cameraLut);
        const int w = scene.texture.width;
        const int h = scene.texture.height;
        const int mode = static_cast<int>(settings.mode);
        const int p3 = displayP3;
        const Vector2 texel{1.0f/w,1.0f/h};
        const float shoulder = !effectiveHalfFloat && settings.halfFloat
            ? std::max(0.45f,look.cameraShoulder-0.07f) : look.cameraShoulder;
        const Vector4 grade[]{
            {look.cameraContrast,look.cameraLift,look.cameraMidtone,shoulder},
            {look.cameraTemperature,look.cameraTint,look.cameraSaturation,look.cameraVibrance},
            {look.cameraGreenHue,look.cameraGreenSat,look.cameraBlueHue,look.cameraBlueSat},
            {look.cameraHighlightChroma,look.cameraGrade,look.cameraToe,look.cameraGrainCorrelation},
            {look.cameraShadowBalance.x,look.cameraShadowBalance.y,look.cameraShadowBalance.z,settings.clipping ? 1.0f : 0.0f},
            {look.cameraMidBalance.x,look.cameraMidBalance.y,look.cameraMidBalance.z,0},
            {look.cameraHighlightBalance.x,look.cameraHighlightBalance.y,look.cameraHighlightBalance.z,0}};
        const Vector4 optics[]{
            {look.cameraSoftness,look.cameraSoftRadius,look.cameraSharpen,look.cameraBloom},
            {look.cameraBloomThreshold,look.cameraBloomRadius,look.cameraHalation,look.cameraHalationRadius},
            {look.cameraAberration,look.cameraVignette,look.cameraDither,0},
            {look.cameraHalationTint.x,look.cameraHalationTint.y,look.cameraHalationTint.z,look.cameraHalationThreshold}};
        const Vector4 grain{float(look.cameraGrainMode),look.cameraGrain,look.cameraGrainSize,look.cameraGrainChroma};
        const int phase = look.cameraGrainFreeze ? 0 : frame;
        SetShaderValue(composite,uniforms[0],&mode,SHADER_UNIFORM_INT);
        SetShaderValue(composite,uniforms[1],&p3,SHADER_UNIFORM_INT);
        SetShaderValue(composite,uniforms[2],&texel,SHADER_UNIFORM_VEC2);
        SetShaderValue(composite,uniforms[3],&settings.exposure,SHADER_UNIFORM_FLOAT);
        SetShaderValue(composite,uniforms[4],&phase,SHADER_UNIFORM_INT);
        SetShaderValueV(composite,uniforms[5],grade,SHADER_UNIFORM_VEC4,7);
        SetShaderValueV(composite,uniforms[6],optics,SHADER_UNIFORM_VEC4,4);
        SetShaderValue(composite,uniforms[7],&grain,SHADER_UNIFORM_VEC4);
        const float size = lutSize;
        SetShaderValue(composite,uniforms[9],&size,SHADER_UNIFORM_FLOAT);
        SetShaderValue(composite,uniforms[10],&look.cameraLutStrength,SHADER_UNIFORM_FLOAT);
        const int filter = settings.point ? TEXTURE_FILTER_POINT : TEXTURE_FILTER_BILINEAR;
        if (filter != previousFilter) {
            SetTextureFilter(scene.texture,filter);
            previousFilter = filter;
        }
        BeginTextureMode(scene);
        ClearBackground({176,212,235,255});
        landscape.Draw(camera,w,h);
        EndTextureMode();

        projectedSun = {};
        Vector3 meterSun{};
        if (effects && ((needDepth && effectiveDepth) || look.cameraVeilingGlare > 0 || temporal)) {
            const Vector3 sun = landscape.DirectionToSun();
            if (Vector3DotProduct(sun,Vector3Subtract(camera.target,camera.position)) > 0) {
                const Vector2 p = GetWorldToScreenEx(Vector3Add(camera.position,Vector3Scale(sun,100)),camera,w,h);
                const float x = p.x/w;
                const float y = 1-p.y/h;
                const float edge = std::max(std::abs(x-0.5f),std::abs(y-0.5f));
                const float fade = std::clamp((0.66f-edge)/0.23f,0.0f,1.0f);
                if (std::isfinite(x) && std::isfinite(y)) {
                    const float radius = std::hypot((x-0.5f)*w/h,y-0.5f);
                    meterSun = {x,y,std::clamp(1.0f-radius/0.5f,0.0f,1.0f)};
                }
                projectedSun = {x,y,drawShafts && effectiveDepth ? fade*look.cameraShafts : 0,fade*look.cameraVeilingGlare};
            }
        }
        if (projectedSun.z > 0) {
            const Vector2 parameters{look.cameraShaftSpread,look.cameraShaftDensity};
            SetShaderValue(scatter,scatterSun,&projectedSun,SHADER_UNIFORM_VEC4);
            SetShaderValue(scatter,scatterSettings,&parameters,SHADER_UNIFORM_VEC2);
            BeginTextureMode(shafts);
            BeginShaderMode(scatter);
            DrawTexturePro(scene.depth,{0,0,float(w),-float(h)},{0,0,240,135},{},0,WHITE);
            EndShaderMode();
            EndTextureMode();
            shaftsVisible = true;
        }
        if (temporal) UpdateAdaptation(look,meterSun,dt);
        const Vector2 temporalValues{meterActive ? 1.0f : 0.0f,look.sunRecovery};
        SetShaderValue(composite,uniforms[15],&temporalValues,SHADER_UNIFORM_VEC2);
        SetShaderValue(composite,uniforms[12],&projectedSun,SHADER_UNIFORM_VEC4);
        SetShaderValue(composite,uniforms[13],&look.cameraShaftTint,SHADER_UNIFORM_VEC3);
    }
    BeginDrawing();
    ClearBackground({176,212,235,255});
    if (!active) landscape.Draw(camera);
}

void CameraPipeline::Present() const {
    if (!active) return;
    BeginShaderMode(composite);
    if (lut.id) SetShaderValueTexture(composite,uniforms[8],lut);
    if (shaftsVisible) SetShaderValueTexture(composite,uniforms[11],shafts.texture);
    if (meterActive) SetShaderValueTexture(composite,uniforms[14],history[historyIndex].texture);
    DrawTexturePro(scene.texture,
                   {0,0,float(scene.texture.width),-float(scene.texture.height)},
                   {0,0,float(GetScreenWidth()),float(GetScreenHeight())},{},0,WHITE);
    EndShaderMode();
}

const char* CameraPipeline::EffectiveFormat() const {
    return !active ? "direct" : effectiveHalfFloat ? "RGBA16F" : "RGBA8";
}

void SelectCameraLook(EnvironmentLook& look, CameraLookMode mode) {
    static_cast<CameraLook&>(look) = CameraLook{};
    look.cameraMode = static_cast<int>(mode);
    switch (mode) {
        case CameraLookMode::Raw:
        case CameraLookMode::Identity:
            look.cameraHeadroom = 0;
            break;
        case CameraLookMode::Digital:
            look.cameraResolution = 2;
            look.cameraShoulder = 0.72f;
            look.cameraBlueSat = 0.84f;
            look.cameraGrainRate = 30;
            look.cameraSaturation = 1.12f;
            look.cameraSoftness = 0.16f;
            look.cameraSharpen = 0.10f;
            look.cameraAberration = 0.22f;
            look.cameraGrainMode = 2;
            look.cameraGrain = 0.019f;
            look.cameraGrainChroma = 0.30f;
            break;
        case CameraLookMode::Film:
        case CameraLookMode::Hybrid:
            look.cameraResolution = mode == CameraLookMode::Hybrid ? 1 : 0;
            look.cameraSoftness = mode == CameraLookMode::Hybrid ? 0.21f : 0.08f;
            look.cameraTemperature = 0.25f;
            look.cameraLift = 0.005f;
            look.cameraSaturation = 0.96f;
            look.cameraHalation = 0.09f;
            look.cameraBlueSat = 0.64f;
            look.cameraGreenSat = 0.70f;
            look.cameraVignette = 0.10f;
            look.cameraGrainMode = 1;
            look.cameraGrain = 0.027f;
            break;
        default:
            break;
    }
}


bool ValidCameraLutName(std::string_view name) {
    if (name == "none" || name == "identity" || name == "alpine") return true;
    if (name.size() < 6 || name.size() > 36 || !name.ends_with(".cube")) return false;
    return std::all_of(name.begin(),name.end()-5,[](unsigned char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
               (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

void CameraPipeline::UpdateLut(std::string_view name) {
    if (name == requestedLut && !reloadLut) return;
    reloadLut = false;
    requestedLut = name;
    if (name == "none") {
        if (lut.id) UnloadTexture(lut);
        lut = {};
        lutSize = 0;
        effectiveLut = "none";
        lutHash.clear();
        return;
    }
    std::vector<Color> pixels;
    int size = 0;
    std::string content;
    auto channel = [](float x) {
        return static_cast<unsigned char>(std::lround(std::clamp(x,0.0f,1.0f)*255));
    };
    if (name == "identity" || name == "alpine") {
        size = 16;
        content = std::string("cgame-built-in-v1:")+std::string(name);
        pixels.reserve(size*size*size);
        const bool alpine = name == "alpine";
        for (int b=0;b<size;++b) {
            for (int g=0;g<size;++g) {
                for (int r=0;r<size;++r) {
                    const float red = r/15.0f, green = g/15.0f, blue = b/15.0f;
                    const float y = red*0.2126f+green*0.7152f+blue*0.0722f;
                    pixels.push_back(alpine ? Color{
                        channel(red+0.025f*(y-red)+0.018f*y*(1-y)),
                        channel(green+0.045f*(y-green)),
                        channel(blue+0.020f*(y-blue)-0.015f*y*(1-y)),255}
                        : Color{channel(red),channel(green),channel(blue),255});
                }
            }
        }
    } else {
#if defined(CGAME_DEV_UI)
        const auto path = std::filesystem::path("presets/luts") / std::string(name);
        std::error_code error;
        if (!ValidCameraLutName(name) || !std::filesystem::is_regular_file(std::filesystem::symlink_status(path,error))) {
            TraceLog(LOG_WARNING,"CAMERA: LUT unavailable (%s), retained %s",requestedLut.c_str(),effectiveLut.c_str());
            return;
        }
        constexpr std::size_t limit = 2*1024*1024;
        std::ifstream file(path,std::ios::binary);
        content.resize(limit+1);
        file.read(content.data(),content.size());
        if (file.bad() || file.gcount() <= 0 || static_cast<std::size_t>(file.gcount()) > limit) {
            TraceLog(LOG_WARNING,"CAMERA: LUT unreadable or exceeds 2 MiB");
            return;
        }
        content.resize(file.gcount());
        std::istringstream lines(content);
        int domains = 0;
        bool title = false;
        bool valid = true;
        for (std::string line; valid && std::getline(lines,line);) {
            line = line.substr(0,line.find('#'));
            std::istringstream row(line);
            row.imbue(std::locale::classic());
            std::string key;
            if (!(row >> key)) continue;
            if (key == "TITLE" && pixels.empty() && !title) {
                title = true;
            } else if (key == "LUT_3D_SIZE" && !size && pixels.empty()) {
                valid = bool(row >> size) && (row >> std::ws).eof() && size >= 2 && size <= 32;
                if (valid) pixels.reserve(size*size*size);
            } else if ((key == "DOMAIN_MIN" || key == "DOMAIN_MAX") && pixels.empty()) {
                const int bit = key == "DOMAIN_MIN" ? 1 : 2;
                float x{},y{},z{};
                const float expected = bit == 1 ? 0.0f : 1.0f;
                valid = !(domains & bit) && bool(row >> x >> y >> z) && (row >> std::ws).eof() &&
                        x == expected && y == expected && z == expected;
                domains |= bit;
            } else {
                row.clear();
                row.seekg(0);
                Vector3 v{};
                valid = size && pixels.size() < static_cast<std::size_t>(size*size*size) &&
                        bool(row >> v.x >> v.y >> v.z) && (row >> std::ws).eof() &&
                        v.x >= 0 && v.x <= 1 && v.y >= 0 && v.y <= 1 && v.z >= 0 && v.z <= 1;
                if (valid) pixels.push_back({channel(v.x),channel(v.y),channel(v.z),255});
            }
        }
        if (!valid || !size || pixels.size() != static_cast<std::size_t>(size*size*size)) {
            TraceLog(LOG_WARNING,"CAMERA: malformed LUT (%s), retained %s",requestedLut.c_str(),effectiveLut.c_str());
            return;
        }
#else
        TraceLog(LOG_WARNING,"CAMERA: local LUTs require the native inspector");
        return;
#endif
    }
    std::vector<Color> atlas(pixels.size());
    for (int b=0;b<size;++b)
        for (int g=0;g<size;++g)
            for (int r=0;r<size;++r)
                atlas[(g*size+b)*size+r] = pixels[(b*size+g)*size+r];
    const Texture2D next = LoadTextureFromImage({atlas.data(),size*size,size,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8});
    if (!IsTextureValid(next)) return;
    SetTextureFilter(next,TEXTURE_FILTER_BILINEAR);
    SetTextureWrap(next,TEXTURE_WRAP_CLAMP);
    if (lut.id) UnloadTexture(lut);
    lut = next;
    lutSize = size;
    effectiveLut = name;
    std::uint64_t hash = 14695981039346656037ull;
    for (unsigned char c : content) hash = (hash ^ c)*1099511628211ull;
    char hex[17];
    std::snprintf(hex,sizeof(hex),"%016llx",static_cast<unsigned long long>(hash));
    lutHash = hex;
}

#if defined(CGAME_DEV_UI)
bool CheckCameraHeadroom() {
    const RenderTexture2D target = LoadCameraTarget(8,2,true);
    if (!target.id) {
        TraceLog(LOG_WARNING,"CAMERA TEST: FP16 unavailable, production will fall back to RGBA8");
        return true;
    }
    const RenderTexture2D resolve = LoadCameraTarget(8,2,false);
    const Shader fill = LoadShaderFromMemory(nullptr,R"(#version 330
        out vec4 pixel;
        void main() {
            const float ramp[] = float[](0.0,0.18,0.5,1.0,1.5,2.0,4.0,3.0);
            pixel = vec4(ramp[int(gl_FragCoord.x)],0.0,0.0,0.5);
        }
    )");
    const Shader sample = LoadShaderFromMemory(nullptr,R"(#version 330
        uniform sampler2D texture0;
        in vec2 fragTexCoord;
        out vec4 pixel;
        void main() { pixel = vec4(texture(texture0,fragTexCoord).rgb/4.0,1.0); }
    )");
    bool ok = resolve.id && fill.id != rlGetShaderIdDefault() && sample.id != rlGetShaderIdDefault();
    if (ok) {
        BeginTextureMode(target);
        ClearBackground(RED);
        BeginShaderMode(fill);
        DrawRectangle(0,0,8,2,WHITE);
        EndShaderMode();
        EndTextureMode();
        BeginTextureMode(resolve);
        BeginShaderMode(sample);
        DrawTextureRec(target.texture,{0,0,8,-2},{},WHITE);
        EndShaderMode();
        EndTextureMode();
        const Image image = LoadImageFromTexture(resolve.texture);
        if (IsImageValid(image)) {
            constexpr float ramp[]{0,0.18f,0.5f,1,1.5f,2,4,3};
            for (int i=0;i<8;++i) {
                const int actual = GetImageColor(image,i,0).r;
                const float expected = (RED.r/255.0f+ramp[i])*0.5f*255/4;
                ok = ok && std::abs(actual-expected) <= 1;
            }
            UnloadImage(image);
        } else ok = false;
    }
    if (sample.id != rlGetShaderIdDefault()) UnloadShader(sample);
    if (fill.id != rlGetShaderIdDefault()) UnloadShader(fill);
    if (resolve.id) UnloadRenderTexture(resolve);
    UnloadRenderTexture(target);
    TraceLog(ok ? LOG_INFO : LOG_ERROR,"CAMERA TEST: FP16 ramp, blend and RGBA8 resolve %s",ok ? "PASS" : "FAIL");
    return ok;
}
#endif
