#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>

#include "vektur/Device.h"

namespace vektur {

class Registry {
public:
    using Factory = std::function<std::unique_ptr<Processor>()>;
    bool add(DeviceDesc desc, Factory f);  // false if the type exists or the descriptor is invalid
    const DeviceDesc* find(const std::string& typeId) const;
    std::shared_ptr<Instance> create(const std::string& typeId, DeviceId id) const;
    std::vector<std::string> types() const;

private:
    struct Entry { DeviceDesc desc; Factory make; };
    std::map<std::string, std::unique_ptr<Entry>> entries_;
};

void registerAllDevices(Registry&);

}  // namespace vektur
