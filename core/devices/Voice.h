// Polyphony shared by the synthesizers: note allocation, click-free stealing, mono and
// legato modes, glide, sustain pedal, envelopes and a modulation matrix.
#pragma once
#include "Dsp.h"

namespace vektur::dsp {

struct Adsr {
    float v = 0.f;
    bool rising = false;
    void on() { rising = true; }
    // a, d, s, r: attack step per sample, decay coefficient, sustain level, release coefficient
    float tick(bool held, float a, float d, float s, float r) {
        if (!held) rising = false, v -= r * v;
        else if (rising) { if ((v += a) >= 1.f) v = 1.f, rising = false; }
        else v += d * (s - v);
        return v;
    }
};
struct AdsrRates {
    float a, d, s, r;
    AdsrRates(float ams, float dms, float sus, float rms, double sr)
        : a(static_cast<float>(1.0 / std::max(1.0, ams * 0.001 * sr))), d(onePole(dms * 0.35, sr)), s(sus), r(onePole(rms * 0.2, sr)) {}
};

struct VoiceBase {
    bool on = false, held = false, key = false, dying = false;
    float kill = 1.f, velocity = 0.f, random = 0.f;
    int note = 60;
    double pitch = 60.0;  // glides towards note
    std::uint64_t born = 0;
};

// V derives from VoiceBase and provides start(bool legato).
template <typename V, int N>
class Notes {
public:
    static constexpr int kSpare = 3;
    std::array<V, static_cast<std::size_t>(N + kSpare)> voices{};
    float bend = 0.f, wheel = 0.f, pressure = 0.f;

    void prepare(double sr) { fade_ = static_cast<float>(1.0 / (0.003 * sr)); }
    void reset() {
        for (auto& v : voices) static_cast<VoiceBase&>(v) = VoiceBase{};
        stack_ = 0, pedal_ = false, bend = wheel = pressure = 0.f, clock_ = 0, noise_ = {};
    }
    enum Mode { Poly, Mono, Legato };
    void configure(int limit, int mode) { limit_ = std::clamp(limit, 1, N), mode_ = mode; }

    void releaseAll() { for (auto& v : voices) v.held = v.key = false; stack_ = 0, pedal_ = false; }
    void handle(const Event& e) {
        switch (e.type) {
            case Event::NoteOn: on(e.number, e.value); break;
            case Event::NoteOff: off(e.number); break;
            case Event::AllOff: releaseAll(); break;
            case Event::PitchBend: bend = e.value; break;
            case Event::Pressure: pressure = e.value; break;
            case Event::Control:
                if (e.number == 1) wheel = e.value;
                if (e.number == 64) {
                    pedal_ = e.value >= 0.5f;
                    if (!pedal_) for (auto& v : voices) if (!v.key) v.held = false;
                }
                break;
            default: break;
        }
    }
    // Per sample and voice: advances glide and the steal fade. Returns the fade gain.
    float advance(V& v, float glide) {
        v.pitch += static_cast<double>(glide) * (v.note - v.pitch);
        if (v.dying && (v.kill -= fade_) <= 0.f) v.kill = 0.f, v.on = false;
        return v.kill;
    }

private:
    void begin(V& v, int note, float vel, double from) {
        static_cast<VoiceBase&>(v) = VoiceBase{};
        v.on = v.held = v.key = true, v.note = note, v.velocity = vel, v.born = ++clock_, v.pitch = from, v.random = noise_.next();
        v.start(false);
    }
    V* spare() {
        V* weakest = nullptr;
        for (auto& v : voices) {
            if (!v.on) return &v;
            if (v.dying && (!weakest || v.kill < weakest->kill)) weakest = &v;
        }
        return weakest ? weakest : &voices[0];
    }
    void on(int note, float vel) {
        const double from = last_ < 0 ? note : last_;
        last_ = note;
        if (mode_ != Poly) {
            drop(note);
            if (stack_ == 16) std::copy(keys_ + 1, keys_ + 16, keys_), --stack_;
            keys_[stack_++] = note;
            for (auto& v : voices)
                if (v.on && !v.dying && v.held) {
                    v.note = note, v.key = true;
                    if (mode_ == Mono) v.velocity = vel, v.start(true);
                    return;
                }
            for (auto& v : voices) if (v.on) v.dying = true;
            begin(*spare(), note, vel, from);
            return;
        }
        int sounding = 0;
        V* victim = nullptr;
        for (auto& v : voices) {
            if (!v.on || v.dying) continue;
            if (v.note == note) { v.held = v.key = false; if (++same_ > 2) v.dying = true, same_ = 0; }
            ++sounding;
            if (!victim || (victim->held && !v.held) || (victim->held == v.held && v.born < victim->born)) victim = &v;
        }
        if (sounding >= limit_ && victim) victim->dying = true;
        begin(*spare(), note, vel, from);
    }
    void off(int note) {
        if (mode_ != Poly) {
            drop(note);
            for (auto& v : voices)
                if (v.on && !v.dying && v.key) {
                    if (stack_) v.note = keys_[stack_ - 1];
                    else v.key = false, v.held = pedal_;
                }
            return;
        }
        for (auto& v : voices) if (v.on && v.key && v.note == note) v.key = false, v.held = pedal_;
    }
    void drop(int note) {
        int w = 0;
        for (int k = 0; k < stack_; ++k) if (keys_[k] != note) keys_[w++] = keys_[k];
        stack_ = w;
    }
    int keys_[17] = {}, stack_ = 0, limit_ = N, mode_ = Poly, last_ = -1, same_ = 0;
    bool pedal_ = false;
    float fade_ = 0.01f;
    std::uint64_t clock_ = 0;
    Noise noise_;
};

// Modulation matrix sources and destinations, shared by the matrix synthesizers.
enum ModSource { SrcOff, SrcLfo1, SrcLfo2, SrcEnv2, SrcEnv3, SrcVelocity, SrcKey, SrcWheel, SrcPressure, SrcCvA, SrcCvB, SrcRandom, kSources };
enum ModTarget { ToOff, ToPitch, ToPitchB, ToShapeA, ToShapeB, ToMix, ToFm, ToCutoff, ToResonance, ToLevel, ToPan, ToRate1, kTargets };

}  // namespace vektur::dsp
