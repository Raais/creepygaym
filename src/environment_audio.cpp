#include "environment_audio.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

bool FootstepClock::Advance(Vector3 before,Vector3 after,float dt,bool sprint) {
    if (!(dt>0 && dt<=0.1f)) {
        Reset();
        return false;
    }
    const float moved = std::hypot(after.x-before.x,after.z-before.z);
    if (!std::isfinite(moved) || moved>3.0f*dt+0.025f) {
        Reset();
        return false;
    }
    if (moved < 0.0001f) {
        idle += dt;
        if (idle>0.25f) distance = 0;
        return false;
    }
    idle = 0;
    const float spacing = sprint ? 0.99f : 0.76f;
    distance += moved;
    if (distance+0.00001f < spacing) return false;
    distance = std::max(0.0f,distance-spacing);
    return true;
}

EnvironmentAudio::~EnvironmentAudio() {
    if (!ready) return;
    for (auto& group : samples)
        for (auto& sound : group)
            if (IsSoundValid(sound)) UnloadSound(sound);
    for (auto& bed : beds)
        if (IsMusicValid(bed)) UnloadMusicStream(bed);
    CloseAudioDevice();
}

void EnvironmentAudio::Initialize() {
    if (attempted) return;
    attempted = true;
    InitAudioDevice();
    ready = IsAudioDeviceReady();
    if (!ready) return;
    // Double-buffered. A 320 ms half at the source rate spans ordinary G rebuild stalls.
    SetAudioStreamBufferSizeDefault(10240);
    constexpr const char* paths[]{"assets/runtime/audio/open-wind.ogg","assets/runtime/audio/needle-wind.ogg"};
    for (int i=0;i<2;++i) {
        if (FileExists(paths[i])) beds[i] = LoadMusicStream(paths[i]);
        if (IsMusicValid(beds[i])) {
            beds[i].looping = true;
            SetMusicVolume(beds[i],0);
            PlayMusicStream(beds[i]);
        }
    }
    for(int group=0;group<2;++group) {
        for(int i=0;i<4;++i) {
            char path[80];
            std::snprintf(path,sizeof(path),"assets/runtime/audio/%s-%d.wav",group ? "ground" : "meadow",i+1);
            if (FileExists(path)) samples[group][i] = LoadSound(path);
        }
    }
    TraceLog(LOG_INFO,"ENV AUDIO: %s",Status());
}

const char* EnvironmentAudio::Status() const {
    if (!ready) return attempted ? "Device unavailable" : "Waiting for entry";
    for (const auto& bed : beds) if (!IsMusicValid(bed)) return "A wind recording is missing";
    for (const auto& group : samples)
        for (const auto& sound : group)
            if (!IsSoundValid(sound)) return "Some footfalls are missing";
    return "Two wind beds, two footfall sets";
}

float EnvironmentAudio::Random() {
    seed ^= seed<<13;
    seed ^= seed>>17;
    seed ^= seed<<5;
    return float(seed & 0xffffffu)/16777216.0f;
}

int EnvironmentAudio::Voices() const {
    if (!ready) return 0;
    int count = 0;
    for (const auto& group : samples)
        for (const auto& sound : group)
            if (IsSoundValid(sound) && IsSoundPlaying(sound)) ++count;
    return count;
}

void EnvironmentAudio::Step(int category,float intensity) {
    if (!ready || muted || master==0 || feet==0 || Voices()>=4) return;
    const int first = int(Random()*4);
    for (int n=0;n<4;++n) {
        const int i = (first+n)%4;
        const Sound sound = samples[category][i];
        if (i==last[category] || !IsSoundValid(sound) || IsSoundPlaying(sound)) continue;
        last[category] = i;
        right = !right;
        SetSoundPan(sound,right ? 0.09f : -0.09f);
        SetSoundPitch(sound,0.96f+0.08f*Random());
        SetSoundVolume(sound,0.28f*feet*intensity*(0.85f+0.30f*Random()));
        PlaySound(sound);
        return;
    }
    // A damaged pack with only one surviving take still plays when that take is free.
    const int available = std::count_if(samples[category].begin(),samples[category].end(),IsSoundValid);
    const int prior = last[category];
    if (available==1 && prior>=0 && IsSoundValid(samples[category][prior]) && !IsSoundPlaying(samples[category][prior]))
        PlaySound(samples[category][prior]);
}

bool EnvironmentAudio::AdvanceFootsteps(Vector3 before,Vector3 after,float dt,bool sprint) {
    return steps.Advance(before,after,dt,sprint);
}

void EnvironmentAudio::PlayFootstep(bool sprint,AudioHabitat habitat) {
    Step(habitat.shore || habitat.litter ? 1 : 0,sprint ? 1.16f : 1);
}

void EnvironmentAudio::Audition(int category) {
    Initialize();
    if (category>=2) {
        audition = category;
        auditionLeft = 0.65f;
        Step(category-2,1);
        return;
    }
    audition = category;
    auditionLeft = 8;
}

void EnvironmentAudio::Update(float dt,bool captured,bool allowAudition,AudioHabitat habitat) {
    if (!captured) StopSteps();
    if (!ready) return;
    dt = std::isfinite(dt) ? std::clamp(dt,0.0f,0.1f) : 0;
    if (auditionLeft>0) auditionLeft -= dt;
    const bool preview = allowAudition && auditionLeft>0;
    if (!allowAudition) auditionLeft = 0;
    const float gain = captured || preview ? 1 : 0;
    fade = std::lerp(fade,gain,1-std::exp(-dt/0.16f));
    forest = std::lerp(forest,habitat.forest,1-std::exp(-dt/0.85f));
    gustTime -= dt;
    if (gustTime<=0) {
        gustTarget = 0.18f+0.78f*Random();
        gustTime = 3.0f+7.0f*Random();
    }
    gust = std::lerp(gust,gustTarget,1-std::exp(-dt/1.7f));
    const float breeze = 0.65f+0.62f*gust;
    SetMasterVolume(muted ? 0 : master*fade);
    if (IsMusicValid(beds[0])) {
        SetMusicVolume(beds[0],0.29f*wind*breeze*fade*(preview ? float(audition==0) : 1-0.70f*forest));
        UpdateMusicStream(beds[0]);
    }
    if (IsMusicValid(beds[1])) {
        SetMusicVolume(beds[1],0.31f*needles*breeze*fade*(preview ? float(audition==1) : 0.08f+0.92f*forest));
        UpdateMusicStream(beds[1]);
    }
}
