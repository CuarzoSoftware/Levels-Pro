#include <Model/Settings.h>
#include <Core/Json.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace LV
{

fs::path Settings::Path()
{
    const char *config { getenv("XDG_CONFIG_HOME") };
    const char *home { getenv("HOME") };
    const fs::path base { config && *config ? fs::path(config) : fs::path(home ? home : "/tmp") / ".config" };
    return base / "levels-pro" / "settings.json";
}

void Settings::load()
{
    std::ifstream file { Path() };

    if (!file)
        return;

    std::stringstream text;
    text << file.rdbuf();
    std::string error;
    const Json root { Json::Parse(text.str(), error) };

    if (!root.isObject())
        return;

    const Json &audioJson { root["audio"] };
    audio.output = audioJson["output"].string();
    audio.input = audioJson["input"].string();
    audio.bufferSize = std::clamp(int(audioJson["bufferSize"].number(audio.bufferSize)), 16, 8192);
    recordingDelay = std::clamp(int(audioJson["recordingDelay"].number()), -8192, 8192);
    softwareMonitoring = audioJson["softwareMonitoring"].boolean(softwareMonitoring);
    focusedMonitoring = audioJson["focusedMonitoring"].boolean(focusedMonitoring);

    midiDisabled.clear();

    for (const Json &name : root["midi"]["disabledInputs"].items())
        if (!name.string().empty())
            midiDisabled.insert(name.string());

    const Json &rec { root["recording"] };
    fileType = rec["fileType"].string() == "aiff" ? FileType::Aiff : FileType::Wave;
    const std::string depth { rec["bitDepth"].string("24") };
    bitDepth = depth == "16" ? WavFormat::PCM16 : depth == "32f" ? WavFormat::Float32 : WavFormat::PCM24;
    countIn = rec["countIn"].boolean(countIn);
    countInBars = std::clamp(int(rec["countInBars"].number(countInBars)), 1, 6);
    metronome = rec["metronome"].boolean(metronome);
}

bool Settings::save() const
{
    Json root { Json::Object() };

    Json audioJson { Json::Object() };
    audioJson.set("output", audio.output);
    audioJson.set("input", audio.input);
    audioJson.set("bufferSize", audio.bufferSize);
    audioJson.set("recordingDelay", recordingDelay);
    audioJson.set("softwareMonitoring", softwareMonitoring);
    audioJson.set("focusedMonitoring", focusedMonitoring);
    root.set("audio", std::move(audioJson));

    Json midi { Json::Object() }, disabled { Json::Array() };

    for (const auto &name : midiDisabled)
        disabled.push(name);

    midi.set("disabledInputs", std::move(disabled));
    root.set("midi", std::move(midi));

    Json rec { Json::Object() };
    rec.set("fileType", fileType == FileType::Aiff ? "aiff" : "wave");
    rec.set("bitDepth", bitDepth == WavFormat::PCM16 ? "16" : bitDepth == WavFormat::Float32 ? "32f" : "24");
    rec.set("countIn", countIn);
    rec.set("countInBars", countInBars);
    rec.set("metronome", metronome);
    root.set("recording", std::move(rec));

    std::error_code ec;
    fs::create_directories(Path().parent_path(), ec);
    std::ofstream file { Path() };

    if (!file)
        return false;

    file << root.dump();
    return bool(file);
}

}
