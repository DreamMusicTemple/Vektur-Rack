#include "vektur/Project.h"

#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace vektur {
namespace {

struct Json {
    enum Kind { Null, Bool, Number, Text, List, Object } kind = Null;
    double number = 0;
    std::string text;
    std::vector<Json> list;
    std::map<std::string, Json> object;
    const Json& operator[](const char* k) const {
        static const Json none;
        const auto it = object.find(k);
        return it == object.end() ? none : it->second;
    }
};

class Parser {
public:
    explicit Parser(const std::string& s) : s_(s) {}
    bool parse(Json& v) { return value(v, 0) && (space(), i_ == s_.size()); }

private:
    void space() { while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_; }
    bool eat(char c) { space(); if (i_ < s_.size() && s_[i_] == c) return ++i_, true; return false; }
    bool word(const char* w) { const std::string t(w); if (s_.compare(i_, t.size(), t)) return false; i_ += t.size(); return true; }
    bool text(std::string& o) {
        if (!eat('"')) return false;
        while (i_ < s_.size() && s_[i_] != '"') {
            char c = s_[i_++];
            if (c == '\\') {
                if (i_ >= s_.size()) return false;
                c = s_[i_++];
                if (c == 'n') c = '\n'; else if (c == 't') c = '\t'; else if (c == 'r') c = '\r'; else if (c == 'b') c = '\b'; else if (c == 'f') c = '\f';
                else if (c == 'u') {
                    if (i_ + 4 > s_.size()) return false;
                    const auto u = std::strtoul(s_.substr(i_, 4).c_str(), nullptr, 16);
                    i_ += 4;
                    if (u < 0x80) o += static_cast<char>(u);
                    else if (u < 0x800) o += static_cast<char>(0xC0 | u >> 6), o += static_cast<char>(0x80 | (u & 63));
                    else o += static_cast<char>(0xE0 | u >> 12), o += static_cast<char>(0x80 | (u >> 6 & 63)), o += static_cast<char>(0x80 | (u & 63));
                    continue;
                }
            }
            o += c;
        }
        return i_ < s_.size() && s_[i_++] == '"';
    }
    bool value(Json& v, int depth) {
        if (depth > 32) return false;
        space();
        if (i_ >= s_.size()) return false;
        const char c = s_[i_];
        if (c == '"') return v.kind = Json::Text, text(v.text);
        if (c == '[') {
            v.kind = Json::List, ++i_;
            if (eat(']')) return true;
            do { v.list.emplace_back(); if (!value(v.list.back(), depth + 1)) return false; } while (eat(','));
            return eat(']');
        }
        if (c == '{') {
            v.kind = Json::Object, ++i_;
            if (eat('}')) return true;
            do {
                std::string k;
                if (!text(k) || !eat(':') || !value(v.object[k], depth + 1)) return false;
            } while (eat(','));
            return eat('}');
        }
        if (word("true")) return v.kind = Json::Bool, v.number = 1, true;
        if (word("false")) return v.kind = Json::Bool, true;
        if (word("null")) return true;
        const char* start = s_.c_str() + i_;
        char* end = nullptr;
        v.number = std::strtod(start, &end), v.kind = Json::Number;
        if (end == start) return false;
        i_ += static_cast<std::size_t>(end - start);
        return true;
    }
    const std::string& s_;
    std::size_t i_ = 0;
};

std::string quote(const std::string& s) {
    std::string o = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += c;
        else if (static_cast<unsigned char>(c) < 32) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += c;
    }
    return o + '"';
}
std::string number(double v) { char b[32]; std::snprintf(b, sizeof b, "%.9g", v); return b; }

std::string mapText(const std::map<int, float>& m) {
    std::string o = "{";
    for (const auto& [k, v] : m) o += (o.size() > 1 ? "," : "") + quote(std::to_string(k)) + ":" + number(static_cast<double>(v));
    return o + "}";
}

std::string safeName(const std::string& s) {
    std::string o;
    for (const char c : s) if (o.size() < 48) o += std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == ' ' ? c : '_';
    return o.empty() ? "sample" : o;
}

bool writeFile(const std::string& path, const void* data, std::size_t size) {
    const auto temp = path + ".tmp";
    std::FILE* f = std::fopen(temp.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(data, 1, size, f) == size && std::fflush(f) == 0;
    return (std::fclose(f) == 0) && ok && std::rename(temp.c_str(), path.c_str()) == 0;
}

Song songFrom(const Json& j) {
    Song s;
    const auto id = [](const Json& v) { return v.number >= 0 && v.number < 4e9 ? static_cast<DeviceId>(v.number) : 0; };
    if (const auto& l = j["loop"].list; l.size() == 3) s.loop = l[0].number > 0.5, s.loopStart = l[1].number, s.loopEnd = l[2].number;
    for (const auto& t : j["tracks"].list) {
        SongTrack x;
        x.id = static_cast<int>(std::clamp(t["id"].number, 0.0, 1e9)), x.device = id(t["device"]), x.name = t["name"].text, x.mute = t["mute"].number > 0.5, x.solo = t["solo"].number > 0.5;
        for (const auto& c : t["clips"].list) {
            SongClip y;
            y.id = static_cast<int>(std::clamp(c["id"].number, 0.0, 1e9)), y.at = c["at"].number, y.length = c["length"].number, y.repeat = c["repeat"].number, y.name = c["name"].text;
            for (const auto& n : c["notes"].list)
                if (n.list.size() == 4 && std::fabs(n.list[2].number) < 1000.0) y.notes.push_back({n.list[0].number, n.list[1].number, static_cast<int>(n.list[2].number), static_cast<float>(n.list[3].number)});
            x.clips.push_back(std::move(y));
        }
        s.tracks.push_back(std::move(x));
    }
    for (const auto& l : j["lanes"].list) {
        SongLane x;
        x.device = id(l["device"]), x.param = static_cast<int>(std::clamp(l["param"].number, -1.0, 1e9)), x.on = l["off"].number < 0.5;
        for (const auto& p : l["points"].list) if (p.list.size() == 2) x.points.push_back({p.list[0].number, static_cast<float>(p.list[1].number)});
        s.lanes.push_back(std::move(x));
    }
    normalise(s);
    return s;
}

// Brings an older project up to date, one version at a time. Add a case per format change.
bool migrate(Json&, int version) { return version == kProjectVersion; }

}  // namespace

std::string songText(const Song& s) {
    std::string o = "{\"loop\":[" + std::string(s.loop ? "1," : "0,") + number(s.loopStart) + "," + number(s.loopEnd) + "],\"tracks\":[";
    const auto comma = [&] { if (o.back() != '[') o += ","; };
    for (const auto& t : s.tracks) {
        comma();
        o += "\n{\"id\":" + std::to_string(t.id) + ",\"device\":" + std::to_string(t.device) + ",\"name\":" + quote(t.name) + (t.mute ? ",\"mute\":true" : "") + (t.solo ? ",\"solo\":true" : "") + ",\"clips\":[";
        for (const auto& c : t.clips) {
            comma();
            o += "\n{\"id\":" + std::to_string(c.id) + ",\"at\":" + number(c.at) + ",\"length\":" + number(c.length) + ",\"repeat\":" + number(c.repeat) + ",\"name\":" + quote(c.name) + ",\"notes\":[";
            for (const auto& n : c.notes) comma(), o += "[" + number(n.at) + "," + number(n.length) + "," + std::to_string(n.note) + "," + number(static_cast<double>(n.velocity)) + "]";
            o += "]}";
        }
        o += "]}";
    }
    o += "],\"lanes\":[";
    for (const auto& l : s.lanes) {
        comma();
        o += "\n{\"device\":" + std::to_string(l.device) + ",\"param\":" + std::to_string(l.param) + (l.on ? "" : ",\"off\":true") + ",\"points\":[";
        for (const auto& p : l.points) comma(), o += "[" + number(p.at) + "," + number(static_cast<double>(p.value)) + "]";
        o += "]}";
    }
    return o + "]}";
}

// The content hash means a save never overwrites audio the previous version needs.
std::string sampleFileName(const Sample& s) {
    std::uint64_t h = 1469598103934665603ull;
    for (const auto& ch : s.level[0]) for (const float v : ch) h = (h ^ static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<double>(v) * 1e6))) * 1099511628211ull;
    char hex[24];
    std::snprintf(hex, sizeof hex, "-%012llx.wav", static_cast<unsigned long long>(h & 0xffffffffffffull));
    return safeName(s.name) + hex;
}

ProjectText writeProject(const RackState& s) {
    ProjectText p;
    std::map<const Sample*, std::string> names;
    auto& o = p.json;
    o = "{\n\"format\":\"vektur-project\",\n\"version\":" + std::to_string(kProjectVersion) + ",\n\"tempo\":" + number(s.tempo) + ",\n\"devices\":[";
    bool first = true;
    for (const auto& d : s.devices) {
        o += (first ? "\n" : ",\n"), first = false;
        o += "{\"id\":" + std::to_string(d.id) + ",\"type\":" + quote(d.type) + ",\"label\":" + quote(d.label) + (d.on ? "" : ",\"off\":true") + (d.group ? ",\"group\":" + std::to_string(d.group) : "") + ",\"params\":" + mapText(d.params);
        if (!d.data.empty()) o += ",\"data\":" + mapText(d.data);
        if (!d.samples.empty()) {
            o += ",\"samples\":{";
            bool one = true;
            for (const auto& [slot, sample] : d.samples) {
                auto& n = names[sample.get()];
                if (n.empty()) {
                    n = sampleFileName(*sample), p.files[n] = sample;
                }
                o += (one ? "" : ",") + quote(std::to_string(slot)) + ":{\"file\":" + quote(n) + ",\"name\":" + quote(sample->name) + "}", one = false;
            }
            o += "}";
        }
        o += "}";
    }
    o += "],\n\"cables\":[", first = true;
    for (const auto& c : s.cables)
        o += (first ? "\n[" : ",\n[") + std::to_string(c.from) + "," + std::to_string(c.outPort) + "," + std::to_string(c.to) + "," + std::to_string(c.inPort) + "]", first = false;
    o += "],\n\"macros\":[", first = true;
    for (const auto& m : s.macros)
        o += (first ? "\n[" : ",\n[") + std::to_string(m.source) + "," + std::to_string(m.output) + "," + std::to_string(m.target) + "," + std::to_string(m.param) + "," + number(static_cast<double>(m.low)) + "," + number(static_cast<double>(m.high)) + "]", first = false;
    o += "],\n\"groups\":[", first = true;
    for (const auto& g : s.groups) o += (first ? "\n[" : ",\n[") + std::to_string(g.id) + "," + quote(g.name) + (g.open ? ",1]" : ",0]"), first = false;
    o += "]";
    if (!s.song.empty()) o += ",\n\"song\":" + songText(s.song);
    o += "\n}\n";
    return p;
}

bool readProject(const std::string& text, const SampleLoader& load, RackState& out, std::vector<std::string>& notes, std::string& error) {
    Json j;
    if (!Parser(text).parse(j) || j["format"].text != "vektur-project") return error = "This is not a Vektur project", false;
    const int version = static_cast<int>(j["version"].number);
    if (version > kProjectVersion) return error = "This project was made with a newer version of Vektur Rack", false;
    if (version < 1 || !migrate(j, version)) return error = "This project's version cannot be read", false;
    RackState s;
    if (j["tempo"].kind == Json::Number) s.tempo = j["tempo"].number;
    std::set<DeviceId> ids;
    std::map<std::string, std::shared_ptr<const Sample>> cache;
    for (const auto& d : j["devices"].list) {
        RackState::Device x;
        x.id = static_cast<DeviceId>(d["id"].number), x.type = d["type"].text, x.label = d["label"].text, x.on = d["off"].number < 0.5, x.group = static_cast<int>(d["group"].number);
        if (!x.id || !ids.insert(x.id).second) return error = "The project's device list is damaged", false;
        for (const auto& [k, v] : d["params"].object) x.params[std::atoi(k.c_str())] = static_cast<float>(v.number);
        for (const auto& [k, v] : d["data"].object) x.data[std::atoi(k.c_str())] = static_cast<float>(v.number);
        for (const auto& [k, v] : d["samples"].object) {
            const auto& file = v["file"].text;
            if (file.empty() || file.find('/') != std::string::npos || file.find("..") != std::string::npos) { notes.push_back("A sample has an unsafe name and was skipped"); continue; }
            auto& c = cache[file];
            if (!c && load) c = load(file);
            if (c) x.samples[std::atoi(k.c_str())] = c;
            else notes.push_back("Missing sample: " + v["name"].text);
        }
        s.devices.push_back(std::move(x));
    }
    CableId id = 1;
    for (const auto& c : j["cables"].list)
        if (c.list.size() == 4) s.cables.push_back({id++, static_cast<DeviceId>(c.list[0].number), static_cast<int>(c.list[1].number), static_cast<DeviceId>(c.list[2].number), static_cast<int>(c.list[3].number)});
    for (const auto& m : j["macros"].list)
        if (m.list.size() == 6) s.macros.push_back({0, static_cast<DeviceId>(m.list[0].number), static_cast<int>(m.list[1].number), static_cast<DeviceId>(m.list[2].number), static_cast<int>(m.list[3].number), static_cast<float>(m.list[4].number), static_cast<float>(m.list[5].number), nullptr});
    for (const auto& g : j["groups"].list)
        if (g.list.size() == 3 && g.list[0].number >= 1 && g.list[0].number < 1e6) s.groups.push_back({static_cast<int>(g.list[0].number), g.list[1].text, g.list[2].number > 0.5});
    s.song = songFrom(j["song"]);
    out = std::move(s);
    return true;
}

bool readSong(const std::string& text, Song& out) {
    Json j;
    if (!Parser(text).parse(j) || j.kind != Json::Object) return false;
    out = songFrom(j);
    return true;
}

bool saveProject(const std::string& folder, const RackState& s, std::string& error) {
    mkdir(folder.c_str(), 0755), mkdir((folder + "/samples").c_str(), 0755);
    const auto p = writeProject(s);
    for (const auto& [name, sample] : p.files) {
        const auto wav = sample->toWav();
        if (!writeFile(folder + "/samples/" + name, wav.data(), wav.size())) return error = "Could not save the sample " + name, false;
    }
    if (!writeFile(folder + "/project.json", p.json.data(), p.json.size())) return error = "Could not save the project", false;
    return true;
}

bool loadProject(const std::string& folder, RackState& out, std::vector<std::string>& notes, std::string& error) {
    std::FILE* f = std::fopen((folder + "/project.json").c_str(), "rb");
    if (!f) return error = "The project could not be opened", false;
    std::string text;
    char b[4096];
    for (std::size_t n; (n = std::fread(b, 1, sizeof b, f)) > 0;) text.append(b, n);
    std::fclose(f);
    return readProject(text, [&](const std::string& n) { return Sample::readWav(folder + "/samples/" + n); }, out, notes, error);
}

}  // namespace vektur
