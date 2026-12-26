// The editable rack: devices and cables. Control thread only.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "vektur/Registry.h"
#include "vektur/Song.h"

namespace vektur {

struct Cable {
    CableId id;
    DeviceId from;
    int outPort;  // index into desc.outputs
    DeviceId to;
    int inPort;   // index into desc.inputs
};

struct MacroState { float last = -1.f; };  // audio thread only, once published

struct Macro {  // moves a parameter from a CV output such as a NEXUS knob
    std::uint32_t id;
    DeviceId source;
    int output;
    DeviceId target;
    int param;          // permanent parameter id
    float low, high;    // positions along the target control, 0..1; low may exceed high
    std::shared_ptr<MacroState> state;
};

struct DeviceGroup {  // a container: devices shown, folded and saved together
    int id;
    std::string name;
    bool open = true;
};

// A complete, self-contained copy of the rack: used for undo, projects and patches.
struct RackState {
    struct Device {
        DeviceId id = 0;
        std::string type, label;
        bool on = true;
        int group = 0;
        std::map<int, float> params;                                       // by permanent id
        std::map<int, float> data;                                         // non-zero entries
        std::map<int, std::shared_ptr<const Sample>> samples;
    };
    std::vector<Device> devices;
    std::vector<Cable> cables;
    std::vector<Macro> macros;
    std::vector<DeviceGroup> groups;
    Song song;
    double tempo = 120.0;
};

enum class ConnectResult { Ok, NoSuchDevice, NoSuchPort, Incompatible, OutputInUse, InputInUse };
const char* describe(ConnectResult);

class Rack {
public:
    explicit Rack(const Registry& r) : registry_(r) {}

    DeviceId add(const std::string& typeId);  // 0 on failure
    bool remove(DeviceId);                    // also removes its cables
    bool move(DeviceId, int newIndex);

    ConnectResult check(DeviceId from, int outPort, DeviceId to, int inPort) const;
    ConnectResult connect(DeviceId from, int outPort, DeviceId to, int inPort, CableId* id = nullptr);
    bool disconnect(CableId);

    bool setParam(DeviceId, int paramId, float value);
    float param(DeviceId, int paramId) const;

    bool setData(DeviceId, int index, float value);
    bool setSample(DeviceId, int slot, std::shared_ptr<const Sample>);
    std::uint32_t addMacro(DeviceId source, int output, DeviceId target, int paramId, float low, float high);  // 0 on failure
    bool removeMacro(std::uint32_t id);
    const std::vector<Macro>& macros() const { return macros_; }

    const Song& song() const { return song_; }
    void setSong(Song);                       // tidied on the way in
    std::uint64_t songVersion() const { return songVersion_; }
    std::shared_ptr<CompiledSong> compileSong() const;

    int addGroup(const std::string& name);
    DeviceGroup* group(int id);
    const std::vector<DeviceGroup>& groups() const { return groups_; }
    bool setGroup(DeviceId, int group);                  // 0 takes it out
    RackState extract(int group) const;                  // one container as a patch
    bool applyPreset(DeviceId, const RackState::Device&);  // same type only; keeps name, place and switch

    RackState snapshot() const;
    // Makes the rack match the state. Devices that already exist keep playing.
    // Returns messages about anything that could not be restored.
    std::vector<std::string> restore(const RackState&);
    // Adds the state's devices beside what is there, with new ids.
    std::vector<std::string> merge(const RackState&, std::vector<DeviceId>* added = nullptr);

    const std::vector<std::shared_ptr<Instance>>& devices() const { return devices_; }
    const std::vector<Cable>& cables() const { return cables_; }
    Instance* find(DeviceId) const;
    void setSampleRate(double sr);            // re-prepares every device

private:
    const Registry& registry_;
    std::vector<std::shared_ptr<Instance>> devices_;
    std::vector<Cable> cables_;
    std::vector<Macro> macros_;
    std::uint32_t nextMacro_ = 1;
    std::vector<DeviceGroup> groups_;
    int nextGroup_ = 1;
    Song song_;
    std::uint64_t songVersion_ = 1;
    std::shared_ptr<Instance> make(const RackState::Device&, DeviceId id, std::vector<std::string>& notes) const;
    static void fill(Instance&, const RackState::Device&);
    DeviceId nextDevice_ = 1;
    CableId nextCable_ = 1;
    double sampleRate_ = 48000.0;
};

}  // namespace vektur
