#pragma once

#include <array>
#include <raylib.h>

struct AudioHabitat {
    float forest = 0;
    bool litter = false;
    bool shore = false;
};

struct FootstepClock {
    bool Advance(Vector3 before,Vector3 after,float dt,bool sprint);
    void Reset() { distance = idle = 0; }
    float distance = 0, idle = 0;
};

class EnvironmentAudio {
public:
    EnvironmentAudio() = default;
    ~EnvironmentAudio();
    EnvironmentAudio(const EnvironmentAudio&) = delete;
    EnvironmentAudio& operator=(const EnvironmentAudio&) = delete;
    void Initialize();
    void Update(float dt,bool captured,bool allowAudition,AudioHabitat habitat);
    void StopSteps() { steps.Reset(); }
    bool AdvanceFootsteps(Vector3 before,Vector3 after,float dt,bool sprint);
    void PlayFootstep(bool sprint,AudioHabitat habitat);
    void Audition(int category);
    const char* Status() const;
    int Voices() const;
    float master = 0.8f, wind = 0.7f, needles = 0.65f, feet = 0.65f;
    bool muted = false;
    float ForestBlend() const { return forest; }

private:
    void Step(int category,float intensity);
    float Random();
    std::array<Music,2> beds{};
    std::array<std::array<Sound,4>,2> samples{};
    FootstepClock steps;
    unsigned seed = 0x1d43d1bu;
    int last[2]{-1,-1};
    int audition = -1;
    float auditionLeft = 0;
    float forest = 0, fade = 0, gust = 0.5f, gustTarget = 0.5f, gustTime = 0;
    bool attempted = false, ready = false, right = false;
};
