// Names for stepped controls, and original starter content.
#pragma once
#include <string>
#include <vector>

#include "vektur/Rack.h"

namespace vektur {

// "Saw", "1/8 dotted", "Electric piano"... Empty when the plain number is the right label.
std::string choiceName(const std::string& typeId, const ParamDesc&, int value);

struct Preset {
    const char* type;
    const char* name;
    const char* kind;
    std::vector<std::pair<int, float>> values;
};
const std::vector<Preset>& presets();
RackState::Device presetState(const Registry&, const Preset&);

// Ready-made containers: several devices with NEXUS macros, inserted as one.
struct Combo { const char* name; const char* note; };
const std::vector<Combo>& combos();
RackState buildCombo(const Registry&, int index);

struct Template { const char* name; const char* note; };
const std::vector<Template>& templates();
RackState buildTemplate(const Registry&, int index);

// Drum loops rendered by the engine itself, so they are free of outside material.
std::shared_ptr<const Sample> factoryLoop(const Registry&, int index);

}  // namespace vektur
