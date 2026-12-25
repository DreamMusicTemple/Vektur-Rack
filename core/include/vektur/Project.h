// Projects as versioned JSON. Samples are written beside the project file.
#pragma once
#include <functional>
#include <string>

#include "vektur/Rack.h"

namespace vektur {

inline constexpr int kProjectVersion = 1;

// Samples are referred to by file name; the names used are returned with their data.
struct ProjectText {
    std::string json;
    std::map<std::string, std::shared_ptr<const Sample>> files;
};
ProjectText writeProject(const RackState&);
std::string sampleFileName(const Sample&);  // name plus a hash of the audio

using SampleLoader = std::function<std::shared_ptr<const Sample>(const std::string& file)>;
// False with a message when the text cannot be read. Missing samples are reported in notes.
bool readProject(const std::string& json, const SampleLoader&, RackState& out, std::vector<std::string>& notes, std::string& error);

// A project is a folder: project.json and samples/. The JSON is replaced atomically,
// so an interrupted save leaves the previous version intact.
bool saveProject(const std::string& folder, const RackState&, std::string& error);
bool loadProject(const std::string& folder, RackState&, std::vector<std::string>& notes, std::string& error);

}  // namespace vektur
