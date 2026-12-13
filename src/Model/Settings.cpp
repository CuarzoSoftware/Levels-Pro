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

    const Json &general { root["general"] };
    const std::string right { general["rightMouseButton"].string() };
    rightButton = right == "tool" ? RightButton::Tool : right == "toolMenu" ? RightButton::ToolMenu :
                  right == "toolAndShortcutMenu" ? RightButton::ToolAndShortcutMenu : RightButton::ShortcutMenu;
    catchOnPlay = general["catchOnPlay"].boolean(catchOnPlay);
    catchOnMove = general["catchOnMove"].boolean(catchOnMove);

    const Json &rec { root["recording"] };
    fileType = rec["fileType"].string() == "aiff" ? FileType::Aiff : FileType::Wave;
    const std::string depth { rec["bitDepth"].string("24") };
    bitDepth = depth == "16" ? WavFormat::PCM16 : depth == "32f" ? WavFormat::Float32 : WavFormat::PCM24;
    takeFolders = rec["overlapping"].string("takeFolders") != "replace";
    const std::string midiOverlapName { rec["overlappingMidi"].string("merge") };
    midiOverlap = midiOverlapName == "createTracks" ? MidiOverlap::CreateTracks : midiOverlapName == "createTracksAndMute" ? MidiOverlap::CreateTracksAndMute :
                  midiOverlapName == "replace" ? MidiOverlap::Replace : MidiOverlap::Merge;
    countIn = rec["countIn"].boolean(countIn);
    countInBars = std::clamp(int(rec["countInBars"].number(countInBars)), 1, 6);
    metronome = rec["metronome"].boolean(metronome);
    clickSimple = rec["clickSimple"].boolean(clickSimple);
    clickWhileRecording = rec["clickWhileRecording"].boolean(clickWhileRecording);
    clickOnlyCountIn = rec["clickOnlyCountIn"].boolean(clickOnlyCountIn);
    clickWhilePlaying = rec["clickWhilePlaying"].boolean(clickWhilePlaying);
    clickVolumeDb = std::clamp(float(rec["clickVolumeDb"].number(clickVolumeDb)), -40.f, 6.f);
    tunerReference = std::clamp(rec["tunerReference"].number(tunerReference), 410.0, 470.0);

    const Json &au { root["automation"] };
    const std::string move { au["moveWithRegions"].string("ask") };
    moveAutomation = move == "never" ? MoveAutomation::Never : move == "always" ? MoveAutomation::Always : MoveAutomation::Ask;
    automationTrails = au["includeTrails"].boolean(automationTrails);
    snapAutomation = au["snap"].boolean(snapAutomation);
    snapAutomationNote = std::clamp(int(au["snapNote"].number(snapAutomationNote)), 0, 64);
    snapAutomationTriplet = au["snapTriplet"].boolean(snapAutomationTriplet);
    snapAutomationOffset = std::clamp(int(au["snapOffset"].number(snapAutomationOffset)), -960, 960);
    automationRampMs = std::clamp(int(au["rampTime"].number(automationRampMs)), 0, 2000);
    const std::string to { au["writeChangesTo"].string("touch") };
    writeModeChangesTo = to == "read" ? AutoMode::Read : to == "latch" ? AutoMode::Latch : AutoMode::Touch;
    const Json &wf { au["writeFor"] };
    writeVolume = wf["volume"].boolean(writeVolume);
    writePan = wf["pan"].boolean(writePan);
    writeMute = wf["mute"].boolean(writeMute);
    writeSend = wf["send"].boolean(writeSend);
    writePlugin = wf["plugin"].boolean(writePlugin);
    autoselectParameter = au["autoselect"].boolean(autoselectParameter);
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

    Json general { Json::Object() };
    general.set("rightMouseButton", rightButton == RightButton::Tool ? "tool" : rightButton == RightButton::ToolMenu ? "toolMenu" :
                                    rightButton == RightButton::ToolAndShortcutMenu ? "toolAndShortcutMenu" : "shortcutMenu");
    general.set("catchOnPlay", catchOnPlay);
    general.set("catchOnMove", catchOnMove);
    root.set("general", std::move(general));

    Json rec { Json::Object() };
    rec.set("fileType", fileType == FileType::Aiff ? "aiff" : "wave");
    rec.set("bitDepth", bitDepth == WavFormat::PCM16 ? "16" : bitDepth == WavFormat::Float32 ? "32f" : "24");
    rec.set("overlapping", takeFolders ? "takeFolders" : "replace");
    rec.set("overlappingMidi", midiOverlap == MidiOverlap::CreateTracks ? "createTracks" : midiOverlap == MidiOverlap::CreateTracksAndMute ? "createTracksAndMute" :
                               midiOverlap == MidiOverlap::Replace ? "replace" : "merge");
    rec.set("countIn", countIn);
    rec.set("countInBars", countInBars);
    rec.set("metronome", metronome);
    rec.set("clickSimple", clickSimple);
    rec.set("clickWhileRecording", clickWhileRecording);
    rec.set("clickOnlyCountIn", clickOnlyCountIn);
    rec.set("clickWhilePlaying", clickWhilePlaying);
    rec.set("clickVolumeDb", double(clickVolumeDb));
    rec.set("tunerReference", tunerReference);
    root.set("recording", std::move(rec));

    Json au { Json::Object() }, wf { Json::Object() };
    au.set("moveWithRegions", moveAutomation == MoveAutomation::Never ? "never" : moveAutomation == MoveAutomation::Always ? "always" : "ask");
    au.set("includeTrails", automationTrails);
    au.set("snap", snapAutomation);
    au.set("snapNote", snapAutomationNote);
    au.set("snapTriplet", snapAutomationTriplet);
    au.set("snapOffset", snapAutomationOffset);
    au.set("rampTime", automationRampMs);
    au.set("writeChangesTo", writeModeChangesTo == AutoMode::Read ? "read" : writeModeChangesTo == AutoMode::Latch ? "latch" : "touch");
    wf.set("volume", writeVolume);
    wf.set("pan", writePan);
    wf.set("mute", writeMute);
    wf.set("send", writeSend);
    wf.set("plugin", writePlugin);
    au.set("writeFor", std::move(wf));
    au.set("autoselect", autoselectParameter);
    root.set("automation", std::move(au));

    std::error_code ec;
    fs::create_directories(Path().parent_path(), ec);
    std::ofstream file { Path() };

    if (!file)
        return false;

    file << root.dump();
    return bool(file);
}

}
