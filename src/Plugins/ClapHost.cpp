#include <Audio/Midi.h>
#include <Plugins/ClapHost.h>
#include <Core/Json.h>
#include <clap/clap.h>
#include <audiobox/kay-ui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <map>
#include <poll.h>
#include <set>
#include <signal.h>
#include <spawn.h>
#include <sstream>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

extern char **environ;
namespace fs = std::filesystem;

namespace LV
{

/* ------------------------------------------- Libraries ----------------------------------------- */

namespace
{

// A .clap file loaded. Never unloaded: plug-ins leave threads and static state behind more often
// than they should, and there are only so many files.
struct Library
{
    void *handle { nullptr };
    const clap_plugin_entry_t *entry { nullptr };
    const clap_plugin_factory_t *factory { nullptr };
};

Library *OpenLibrary(const std::string &path, std::string &error)
{
    static std::map<std::string, Library> libraries;

    if (const auto it { libraries.find(path) }; it != libraries.end())
        return &it->second;

    Library lib;
    lib.handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);

    if (!lib.handle)
    {
        const char *why { dlerror() };
        error = why ? why : "It couldn't be loaded";
        return nullptr;
    }

    lib.entry = static_cast<const clap_plugin_entry_t*>(dlsym(lib.handle, "clap_entry"));

    if (!lib.entry || !clap_version_is_compatible(lib.entry->clap_version) || !lib.entry->init || !lib.entry->get_factory)
    {
        error = "It isn't a CLAP plug-in this version can use";
        dlclose(lib.handle);
        return nullptr;
    }

    if (!lib.entry->init(path.c_str()))
    {
        error = "The plug-in file failed to start";
        dlclose(lib.handle);
        return nullptr;
    }

    lib.factory = static_cast<const clap_plugin_factory_t*>(lib.entry->get_factory(CLAP_PLUGIN_FACTORY_ID));

    if (!lib.factory)
    {
        error = "It has no plug-ins";
        return nullptr;
    }

    return &(libraries[path] = lib);
}

std::string Str(const char *s) { return s ? s : ""; }

// The main thread is the one that loads the first plug-in
std::thread::id &MainThread()
{
    static std::thread::id id { std::this_thread::get_id() };
    return id;
}

// While a plug-in is torn down the main thread plays the audio thread's part (stop_processing)
thread_local bool ActingAsAudioThread { false };

/* ----------------------------------------- Host callbacks -------------------------------------- */

PluginInstance *Self(const clap_host_t *host) { return static_cast<PluginInstance*>(host->host_data); }

const clap_host_thread_check_t ThreadCheck {
    .is_main_thread = [](const clap_host_t *) { return std::this_thread::get_id() == MainThread() && !ActingAsAudioThread; },
    .is_audio_thread = [](const clap_host_t *) { return std::this_thread::get_id() != MainThread() || ActingAsAudioThread; }
};

const clap_host_log_t Log {
    .log = [](const clap_host_t *, clap_log_severity severity, const char *msg) {
        if (severity >= CLAP_LOG_WARNING && getenv("LEVELS_PRO_PLUGIN_LOG"))
            fprintf(stderr, "[plug-in] %s\n", msg ? msg : "");
    }
};

const clap_host_params_t Params {
    .rescan = [](const clap_host_t *host, clap_param_rescan_flags) { Self(host)->rescanRequested.store(true); },
    .clear = [](const clap_host_t *, clap_id, clap_param_clear_flags) {},
    // E.g. a parameter edited in its window while the engine sleeps: it processes again
    .request_flush = [](const clap_host_t *) { PluginInstance::Activity().fetch_add(1, std::memory_order_release); }
};

// Its state changed in a way the parameters don't tell (the project then asks to be saved)
const clap_host_state_t State { .mark_dirty = [](const clap_host_t *host) { Self(host)->stateChanged.store(true); } };
// Called while it's being activated (the only time CLAP lets it change): read again right after
const clap_host_latency_t Latency { .changed = [](const clap_host_t *host) { Self(host)->latencyChanged.store(true); } };

const clap_host_audio_ports_t AudioPorts {
    .is_rescan_flag_supported = [](const clap_host_t *, uint32_t) { return false; },
    .rescan = [](const clap_host_t *, uint32_t) {}
};

// The plug-in windows show it (see PluginWindow)
const clap_host_kay_ui_t KayUi {
    .request_resize = [](const clap_host_t *host, uint32_t width, uint32_t height) {
        PluginInstance *self { Self(host) };
        return self->onResizeRequest && self->onResizeRequest(width, height);
    }
};

const void *GetExtension(const clap_host_t *, const char *id)
{
    if (!strcmp(id, CLAP_EXT_THREAD_CHECK)) return &ThreadCheck;
    if (!strcmp(id, CLAP_EXT_LOG)) return &Log;
    if (!strcmp(id, CLAP_EXT_PARAMS)) return &Params;
    if (!strcmp(id, CLAP_EXT_STATE)) return &State;
    if (!strcmp(id, CLAP_EXT_LATENCY)) return &Latency;
    if (!strcmp(id, CLAP_EXT_AUDIO_PORTS)) return &AudioPorts;
    if (!strcmp(id, CLAP_EXT_KAY_UI)) return &KayUi;
    return nullptr; // No gui extension (X11 windows): a Kay user interface, or the host draws the parameters itself
}

}

/* -------------------------------------------- Scanning ----------------------------------------- */

bool PluginInfo::instrument() const noexcept
{
    return std::find(features.begin(), features.end(), std::string(CLAP_PLUGIN_FEATURE_INSTRUMENT)) != features.end();
}

std::string PluginInfo::category() const
{
    // The first group one of its features belongs to (a limiter for mastering: Dynamics)
    static const std::vector<std::pair<std::string, std::vector<const char*>>> Groups {
        { "EQ",            { CLAP_PLUGIN_FEATURE_EQUALIZER } },
        { "Dynamics",      { CLAP_PLUGIN_FEATURE_COMPRESSOR, CLAP_PLUGIN_FEATURE_LIMITER, CLAP_PLUGIN_FEATURE_EXPANDER,
                             CLAP_PLUGIN_FEATURE_GATE, CLAP_PLUGIN_FEATURE_TRANSIENT_SHAPER, CLAP_PLUGIN_FEATURE_DEESSER } },
        { "Reverb",        { CLAP_PLUGIN_FEATURE_REVERB } },
        { "Delay",         { CLAP_PLUGIN_FEATURE_DELAY } },
        { "Distortion",    { CLAP_PLUGIN_FEATURE_DISTORTION } },
        { "Filter",        { CLAP_PLUGIN_FEATURE_FILTER } },
        { "Modulation",    { CLAP_PLUGIN_FEATURE_PHASER, CLAP_PLUGIN_FEATURE_FLANGER, CLAP_PLUGIN_FEATURE_CHORUS,
                             CLAP_PLUGIN_FEATURE_TREMOLO } },
        { "Pitch",         { CLAP_PLUGIN_FEATURE_PITCH_SHIFTER, CLAP_PLUGIN_FEATURE_PITCH_CORRECTION,
                             CLAP_PLUGIN_FEATURE_FREQUENCY_SHIFTER } },
        { "Metering",      { CLAP_PLUGIN_FEATURE_ANALYZER } },
        { "Multi Effects", { CLAP_PLUGIN_FEATURE_MULTI_EFFECTS } },
        { "Specialized",   { CLAP_PLUGIN_FEATURE_RESTORATION, CLAP_PLUGIN_FEATURE_GLITCH, CLAP_PLUGIN_FEATURE_GRANULAR,
                             CLAP_PLUGIN_FEATURE_PHASE_VOCODER } },
        { "Utility",       { CLAP_PLUGIN_FEATURE_UTILITY, CLAP_PLUGIN_FEATURE_MIXING, CLAP_PLUGIN_FEATURE_MASTERING } },
    };

    for (const auto &[group, tags] : Groups)
        for (const char *tag : tags)
            if (std::find(features.begin(), features.end(), tag) != features.end())
                return group;

    return "Other";
}

const std::vector<std::string> &PluginInfo::Categories()
{
    static const std::vector<std::string> List { "Delay", "Distortion", "Dynamics", "EQ", "Filter", "Metering", "Modulation",
                                                 "Multi Effects", "Pitch", "Reverb", "Specialized", "Utility", "Other" };
    return List;
}

bool PluginInfo::effect() const noexcept
{
    bool effect { false };

    for (const auto &f : features)
    {
        if (f == CLAP_PLUGIN_FEATURE_INSTRUMENT || f == CLAP_PLUGIN_FEATURE_NOTE_EFFECT || f == CLAP_PLUGIN_FEATURE_NOTE_DETECTOR)
            return false;

        effect |= f == CLAP_PLUGIN_FEATURE_AUDIO_EFFECT || f == CLAP_PLUGIN_FEATURE_ANALYZER;
    }

    return effect;
}

std::vector<PluginInfo> ScanClapFile(const fs::path &file, std::string &error)
{
    std::vector<PluginInfo> found;
    Library *lib { OpenLibrary(file.string(), error) };

    if (!lib)
        return found;

    const uint32_t count { lib->factory->get_plugin_count(lib->factory) };

    for (uint32_t i = 0; i < count; i++)
    {
        const clap_plugin_descriptor_t *d { lib->factory->get_plugin_descriptor(lib->factory, i) };

        if (!d || !d->id || !d->name || !clap_version_is_compatible(d->clap_version))
            continue;

        PluginInfo info;
        info.id = d->id;
        info.name = d->name;
        info.vendor = Str(d->vendor);
        info.path = file.string();

        for (const char *const *f = d->features; f && *f; f++)
            info.features.emplace_back(*f);

        found.emplace_back(std::move(info));
    }

    return found;
}

std::vector<fs::path> FindClapFiles()
{
    std::vector<fs::path> dirs;

    if (const char *env { getenv("CLAP_PATH") })
    {
        std::stringstream paths { env };

        for (std::string dir; std::getline(paths, dir, ':'); )
            if (!dir.empty())
                dirs.emplace_back(dir);
    }

    if (const char *home { getenv("HOME") })
        dirs.emplace_back(fs::path(home) / ".clap");

    for (const char *dir : { "/usr/local/lib64/clap", "/usr/local/lib/clap", "/usr/lib64/clap", "/usr/lib/clap" })
        dirs.emplace_back(dir);

    // Debian's multiarch libdirs (e.g. /usr/lib/aarch64-linux-gnu/clap), where plug-ins installed
    // to <libdir>/clap end up
    for (const char *lib : { "/usr/local/lib", "/usr/lib" })
    {
        std::error_code ec;

        for (fs::directory_iterator it { lib, ec }, end; !ec && it != end; it.increment(ec))
            if (it->path().filename().string().find("-linux-") != std::string::npos && fs::is_directory(it->path() / "clap", ec))
                dirs.emplace_back(it->path() / "clap");
    }

    std::vector<fs::path> files;
    std::set<std::string> seen;

    for (const auto &dir : dirs)
    {
        std::error_code ec;

        for (fs::recursive_directory_iterator it { dir, fs::directory_options::follow_directory_symlink | fs::directory_options::skip_permission_denied, ec }, end; !ec && it != end; it.increment(ec))
            if (it->path().extension() == ".clap" && it->is_regular_file(ec))
                if (const auto real { fs::weakly_canonical(it->path(), ec).string() }; seen.insert(real).second)
                    files.emplace_back(it->path());
    }

    std::sort(files.begin(), files.end());
    return files;
}

int ScanClapMain(const char *file)
{
    // Whatever the plug-ins print while loading stays out of the answer
    const int out { dup(STDOUT_FILENO) };
    dup2(STDERR_FILENO, STDOUT_FILENO);
    std::string error;
    const auto found { ScanClapFile(file, error) };
    std::string text;

    const auto clean { [](std::string s){
        for (char &c : s)
            if (c == '\t' || c == '\n' || c == '\r')
                c = ' ';

        return s;
    } };

    for (const auto &p : found)
    {
        text += clean(p.id) + '\t' + clean(p.name) + '\t' + clean(p.vendor) + '\t';

        for (size_t i = 0; i < p.features.size(); i++)
            text += (i ? "," : "") + clean(p.features[i]);

        text += '\n';
    }

    text += "END\n";
    const ssize_t written { write(out, text.data(), text.size()) };

    // No destructors: some plug-ins crash in theirs
    _exit(written == ssize_t(text.size()) ? 0 : 1);
}

// Runs the scanner on a file and reads its answer. False if it crashed, hung or made no sense.
static bool ScanInChild(const fs::path &scanner, const fs::path &file, std::vector<PluginInfo> &found)
{
    int fds[2];

    if (pipe(fds) != 0)
        return false;

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&actions, fds[0]);
    posix_spawn_file_actions_addclose(&actions, fds[1]);
    const std::string exe { scanner.string() }, arg { file.string() };
    char *const argv[] { const_cast<char*>(exe.c_str()), const_cast<char*>("--scan-clap"), const_cast<char*>(arg.c_str()), nullptr };
    pid_t pid { -1 };
    const int spawned { posix_spawn(&pid, exe.c_str(), &actions, nullptr, argv, environ) };
    posix_spawn_file_actions_destroy(&actions);
    close(fds[1]);

    if (spawned != 0)
    {
        close(fds[0]);
        return false;
    }

    // 20 seconds for a file, however many plug-ins it has
    std::string text;
    char buf[4096];
    int left { 20000 };

    while (left > 0)
    {
        pollfd pfd { fds[0], POLLIN, 0 };
        const int r { poll(&pfd, 1, 100) };
        left -= 100;

        if (r <= 0)
            continue;

        const ssize_t n { read(fds[0], buf, sizeof(buf)) };

        if (n <= 0)
            break;

        text.append(buf, size_t(n));
    }

    close(fds[0]);

    if (left <= 0)
        kill(pid, SIGKILL);

    int status { 0 };
    waitpid(pid, &status, 0);

    if (text.size() < 4 || text.compare(text.size() - 4, 4, "END\n") != 0)
        return false;

    std::stringstream lines { text };

    for (std::string line; std::getline(lines, line) && line != "END"; )
    {
        std::vector<std::string> cols;
        std::stringstream fields { line };

        for (std::string col; std::getline(fields, col, '\t'); )
            cols.emplace_back(col);

        if (cols.size() < 3 || cols[0].empty())
            continue;

        PluginInfo info;
        info.id = cols[0];
        info.name = cols[1];
        info.vendor = cols[2];
        info.path = file.string();

        if (cols.size() > 3)
        {
            std::stringstream features { cols[3] };

            for (std::string f; std::getline(features, f, ','); )
                info.features.emplace_back(f);
        }

        found.emplace_back(std::move(info));
    }

    return true;
}

std::vector<PluginInfo> ScanPlugins(const fs::path &scanner)
{
    // What's known from the last time, by file: valid while its size and date are the same
    const char *home { getenv("HOME") }, *xdg { getenv("XDG_CACHE_HOME") };
    const fs::path cacheFile { (xdg && *xdg ? fs::path(xdg) : fs::path(home ? home : "/tmp") / ".cache") / "levels-pro" / "clap.json" };
    std::map<std::string, Json> known;

    {
        std::ifstream in { cacheFile };
        std::stringstream text;
        text << in.rdbuf();
        std::string error;

        const Json root { Json::Parse(text.str(), error) };

        for (const Json &f : root["files"].items())
            known[f["path"].string()] = f;
    }

    std::vector<PluginInfo> all;
    Json files { Json::Array() };

    for (const fs::path &file : FindClapFiles())
    {
        struct stat st {};

        if (stat(file.c_str(), &st) != 0)
            continue;

        std::vector<PluginInfo> found;
        const auto it { known.find(file.string()) };
        bool ok { true };

        if (it != known.end() && it->second["size"].number() == double(st.st_size) && it->second["mtime"].number() == double(st.st_mtime))
        {
            ok = it->second["ok"].boolean(true);

            for (const Json &p : it->second["plugins"].items())
            {
                PluginInfo info;
                info.id = p["id"].string();
                info.name = p["name"].string();
                info.vendor = p["vendor"].string();
                info.path = file.string();

                for (const Json &f : p["features"].items())
                    info.features.emplace_back(f.string());

                found.emplace_back(std::move(info));
            }
        }
        else
            ok = ScanInChild(scanner, file, found);

        // Remembered even if it failed: a file that crashes isn't tried again until it changes
        Json entry { Json::Object() }, plugins { Json::Array() };
        entry.set("path", file.string());
        entry.set("size", double(st.st_size));
        entry.set("mtime", double(st.st_mtime));
        entry.set("ok", ok);

        for (const auto &p : found)
        {
            Json jp { Json::Object() }, features { Json::Array() };
            jp.set("id", p.id);
            jp.set("name", p.name);
            jp.set("vendor", p.vendor);

            for (const auto &f : p.features)
                features.push(f);

            jp.set("features", std::move(features));
            plugins.push(std::move(jp));
        }

        entry.set("plugins", std::move(plugins));
        files.push(std::move(entry));
        all.insert(all.end(), found.begin(), found.end());
    }

    std::error_code ec;
    fs::create_directories(cacheFile.parent_path(), ec);
    Json root { Json::Object() };
    root.set("files", std::move(files));
    std::ofstream(cacheFile) << root.dump();

    std::sort(all.begin(), all.end(), [](const PluginInfo &a, const PluginInfo &b){
        return std::lexicographical_compare(a.name.begin(), a.name.end(), b.name.begin(), b.name.end(),
                                            [](char x, char y){ return std::tolower(static_cast<unsigned char>(x)) < std::tolower(static_cast<unsigned char>(y)); });
    });

    return all;
}

/* -------------------------------------------- Instance ----------------------------------------- */

std::shared_ptr<PluginInstance> PluginInstance::Create(const std::string &path, const std::string &id, int sampleRate, std::string &error)
{
    MainThread();
    Library *lib { OpenLibrary(path, error) };

    if (!lib)
        return nullptr;

    std::shared_ptr<PluginInstance> self { new PluginInstance };
    self->m_host = std::make_unique<clap_host>();
    clap_host &host { *self->m_host };
    host.clap_version = CLAP_VERSION;
    host.host_data = self.get();
    host.name = "Levels Pro";
    host.vendor = "Cuarzo Software";
    host.url = "https://github.com/CuarzoSoftware/Levels-Pro";
    host.version = "0.1.0";
    host.get_extension = &GetExtension;
    host.request_restart = [](const clap_host_t *h) { Self(h)->restartRequested.store(true); };
    host.request_process = [](const clap_host_t *) { PluginInstance::Activity().fetch_add(1, std::memory_order_release); };
    host.request_callback = [](const clap_host_t *h) { Self(h)->callbackRequested.store(true); };

    const clap_plugin *plugin { lib->factory->create_plugin(lib->factory, &host, id.c_str()) };

    if (!plugin)
    {
        error = "The plug-in isn't in its file anymore";
        return nullptr;
    }

    if (!plugin->init(plugin))
    {
        plugin->destroy(plugin);
        error = "The plug-in failed to start";
        return nullptr;
    }

    self->m_plugin = plugin;
    self->m_name = plugin->desc && plugin->desc->name ? plugin->desc->name : id;
    self->m_vendor = plugin->desc ? Str(plugin->desc->vendor) : "";
    self->m_paramsExt = static_cast<const clap_plugin_params*>(plugin->get_extension(plugin, CLAP_EXT_PARAMS));
    self->m_stateExt = static_cast<const clap_plugin_state*>(plugin->get_extension(plugin, CLAP_EXT_STATE));

    // Its audio ports: every one gets buffers, the first of each side carries the channel's audio
    const auto *ports { static_cast<const clap_plugin_audio_ports_t*>(plugin->get_extension(plugin, CLAP_EXT_AUDIO_PORTS)) };

    for (const bool input : { true, false })
    {
        auto &list { input ? self->m_inputs : self->m_outputs };
        const uint32_t count { ports ? ports->count(plugin, input) : 1 };

        for (uint32_t i = 0; i < count; i++)
        {
            clap_audio_port_info_t info {};
            info.channel_count = 2;

            if (ports && !ports->get(plugin, i, input, &info))
                info.channel_count = 0;

            Port port;
            port.name = info.name[0] ? std::string(info.name, strnlen(info.name, sizeof(info.name))) : "Output " + std::to_string(i + 1);
            port.channels = std::min<uint32_t>(info.channel_count, 32);
            port.data.assign(port.channels, std::vector<float>(MaxBlock, 0.f));

            for (auto &channel : port.data)
                port.pointers.emplace_back(channel.data());

            list.emplace_back(std::move(port));
        }
    }

    // Instruments take notes
    if (const auto *notes { static_cast<const clap_plugin_note_ports_t*>(plugin->get_extension(plugin, CLAP_EXT_NOTE_PORTS)) })
        self->m_noteInput = notes->count(plugin, true) > 0;

    if (self->m_outputs.empty() || self->m_outputs.front().channels == 0)
    {
        error = "The plug-in has no audio output";
        return nullptr; // Destroyed by ~PluginInstance
    }

    if (!plugin->activate(plugin, double(sampleRate), 1, MaxBlock))
    {
        error = "The plug-in couldn't be set up for " + std::to_string(sampleRate) + " Hz";
        return nullptr;
    }

    self->m_active = true;
    self->m_sampleRate = sampleRate;
    self->readParams();
    self->readLatency();
    return self;
}

PluginInstance::~PluginInstance()
{
    if (!m_plugin)
        return;

    // Nothing is rendering it anymore (the snapshots holding it are gone): the stop that belongs to
    // the audio thread is done from here
    if (m_processing)
    {
        ActingAsAudioThread = true;
        m_plugin->stop_processing(m_plugin);
        ActingAsAudioThread = false;
    }

    if (m_active)
        m_plugin->deactivate(m_plugin);

    m_plugin->destroy(m_plugin);
}

void PluginInstance::readParams()
{
    m_params.clear();

    if (!m_paramsExt)
        return;

    const uint32_t count { m_paramsExt->count(m_plugin) };

    for (uint32_t i = 0; i < count; i++)
    {
        clap_param_info_t info {};

        if (!m_paramsExt->get_info(m_plugin, i, &info))
            continue;

        PluginParam p;
        p.id = info.id;
        p.name = info.name;
        p.module = info.module;
        p.min = info.min_value;
        p.max = info.max_value;
        p.def = info.default_value;
        p.stepped = info.flags & CLAP_PARAM_IS_STEPPED;
        p.readOnly = info.flags & CLAP_PARAM_IS_READONLY;
        p.hidden = info.flags & CLAP_PARAM_IS_HIDDEN;
        p.bypass = info.flags & CLAP_PARAM_IS_BYPASS;
        p.cookie = info.cookie;
        m_params.emplace_back(std::move(p));
    }
}

double PluginInstance::paramValue(size_t index) const noexcept
{
    double value { 0.0 };

    if (index < m_params.size() && m_paramsExt)
        m_paramsExt->get_value(m_plugin, m_params[index].id, &value);

    return value;
}

std::string PluginInstance::paramText(size_t index, double value) const
{
    char text[128] {};

    if (index < m_params.size() && m_paramsExt && m_paramsExt->value_to_text(m_plugin, m_params[index].id, value, text, sizeof(text)) && text[0])
        return text;

    snprintf(text, sizeof(text), "%.2f", value);
    return text;
}

void PluginInstance::setParam(size_t index, double value) noexcept
{
    if (index >= m_params.size())
        return;

    const PluginParam &p { m_params[index] };
    const uint32_t head { m_queueHead.load(std::memory_order_relaxed) }, next { (head + 1) % QueueSize };

    // Full (the renderer is stuck): this change is dropped, the next ones will get through
    if (next == m_queueTail.load(std::memory_order_acquire))
        return;

    m_queue[head] = { p.id, p.cookie, std::clamp(value, p.min, p.max) };
    m_queueHead.store(next, std::memory_order_release);
    Activity().fetch_add(1, std::memory_order_release);
}

std::atomic<uint32_t> &PluginInstance::Activity() noexcept
{
    static std::atomic<uint32_t> activity { 0 };
    return activity;
}

void PluginInstance::automateParam(size_t, uint32_t id, void *cookie, double value) noexcept
{
    // The latest value of each parameter: one event per block
    for (int i = 0; i < m_automatedCount; i++)
        if (m_automated[i].id == id)
        {
            m_automated[i].value = value;
            return;
        }

    if (m_automatedCount < MaxAutomated)
        m_automated[m_automatedCount++] = { id, cookie, value };
}

void PluginInstance::pushEdit(const Edit &edit) noexcept
{
    const uint32_t head { m_editsHead.load(std::memory_order_relaxed) }, next { (head + 1) % EditsSize };

    // Full (the main thread isn't reading): dropped
    if (next == m_editsTail.load(std::memory_order_acquire))
        return;

    m_edits[head] = edit;
    m_editsHead.store(next, std::memory_order_release);
}

void PluginInstance::takeEdits(std::vector<Edit> &out)
{
    uint32_t tail { m_editsTail.load(std::memory_order_relaxed) };
    const uint32_t head { m_editsHead.load(std::memory_order_acquire) };

    while (tail != head)
    {
        out.push_back(m_edits[tail]);
        tail = (tail + 1) % EditsSize;
    }

    m_editsTail.store(tail, std::memory_order_release);
}

std::vector<uint8_t> PluginInstance::saveState() const
{
    std::vector<uint8_t> data;

    if (!m_stateExt)
        return data;

    clap_ostream_t stream;
    stream.ctx = &data;
    stream.write = [](const clap_ostream_t *s, const void *buffer, uint64_t size) -> int64_t {
        auto &out { *static_cast<std::vector<uint8_t>*>(s->ctx) };
        const auto *bytes { static_cast<const uint8_t*>(buffer) };
        out.insert(out.end(), bytes, bytes + size);
        return int64_t(size);
    };

    if (!m_stateExt->save(m_plugin, &stream))
        data.clear();

    return data;
}

bool PluginInstance::loadState(const std::vector<uint8_t> &state)
{
    if (!m_stateExt || state.empty())
        return false;

    struct Reader { const std::vector<uint8_t> *data; size_t pos; } reader { &state, 0 };
    clap_istream_t stream;
    stream.ctx = &reader;
    stream.read = [](const clap_istream_t *s, void *buffer, uint64_t size) -> int64_t {
        auto &r { *static_cast<Reader*>(s->ctx) };
        const size_t n { std::min<size_t>(size, r.data->size() - r.pos) };
        memcpy(buffer, r.data->data() + r.pos, n);
        r.pos += n;
        return int64_t(n);
    };

    const bool loaded { m_stateExt->load(m_plugin, &stream) };
    stateChanged.store(false); // Some plug-ins mark it while it's loaded: it's what the project has
    return loaded;
}

const void *PluginInstance::extension(const char *id) const noexcept
{
    return m_plugin && m_plugin->get_extension ? m_plugin->get_extension(m_plugin, id) : nullptr;
}

bool PluginInstance::idle()
{
    if (callbackRequested.exchange(false) && m_plugin->on_main_thread)
        m_plugin->on_main_thread(m_plugin);

    if (rescanRequested.exchange(false))
    {
        readParams();
        m_paramsGeneration++;
    }

    const uint32_t before { latency() };

    if (restartRequested.exchange(false))
        restart();

    return latency() != before;
}

void PluginInstance::readLatency()
{
    latencyChanged.store(false);
    const auto *ext { static_cast<const clap_plugin_latency_t*>(extension(CLAP_EXT_LATENCY)) };
    // A second at most: anything past that is a plug-in confused
    const uint32_t frames { m_active && ext && ext->get ? std::min<uint32_t>(ext->get(m_plugin), uint32_t(m_sampleRate)) : 0 };
    m_latency.store(frames);

    // The bypass delay: a power of two holding the latency and a block
    size_t size { 0 };

    if (frames > 0)
        for (size = 1; size < size_t(frames) + MaxBlock; size <<= 1) {}

    for (auto &ring : m_ring)
        if (ring.size() != size)
            ring.assign(size, 0.f);

    m_ringWrite = 0;
}

void PluginInstance::restart()
{
    if (!m_plugin)
        return;

    // Whatever is rendering it lets it be (one process() may still be running: it's short)
    m_owned.store(true);

    while (m_busy.load())
        std::this_thread::yield();

    if (m_processing)
    {
        ActingAsAudioThread = true;
        m_plugin->stop_processing(m_plugin);
        ActingAsAudioThread = false;
        m_processing = false;
    }

    if (m_active)
    {
        m_plugin->deactivate(m_plugin);
        m_active = false;
    }

    m_active = m_plugin->activate(m_plugin, double(m_sampleRate), 1, MaxBlock);
    m_failed = !m_active;
    readLatency();
    m_owned.store(false);
}

void PluginInstance::delay(float *left, float *right, int frames, bool output) noexcept
{
    const size_t size { m_ring[0].size() };

    if (size == 0)
        return;

    const size_t mask { size - 1 }, lat { latency() };
    float *io[2] { left, right };

    for (int c = 0; c < 2; c++)
    {
        float *ring { m_ring[c].data() };

        for (int i = 0; i < frames; i++)
        {
            const size_t w { (m_ringWrite + size_t(i)) & mask };
            ring[w] = io[c][i];

            if (output)
                io[c][i] = ring[(w + size - lat) & mask];
        }
    }

    m_ringWrite = (m_ringWrite + size_t(frames)) & mask;
}

const float *PluginInstance::output(size_t port, int channel) const noexcept
{
    if (!m_played || port == 0 || port >= std::min<size_t>(m_outputs.size(), 16) || m_outputs[port].channels == 0)
        return nullptr;

    const Port &p { m_outputs[port] };
    return p.data[std::min<size_t>(size_t(std::max(channel, 0)), p.channels - 1)].data();
}

void PluginInstance::process(float *left, float *right, int frames, const NoteEvent *notes, int noteCount,
                             const uint8_t (*midi)[3], int midiCount) noexcept
{
    // Not while the main thread has it (restart()): the audio passes through
    m_busy.store(true);
    struct Done { std::atomic<bool> &busy; ~Done() { busy.store(false, std::memory_order_release); } } done { m_busy };
    m_played = false;

    if (m_owned.load() || !m_active || m_failed || frames <= 0 || frames > MaxBlock)
        return;

    // Bypassed: delayed as much as it delays, so nothing moves in time. Its input is always kept,
    // so bypassing doesn't play what came before
    const bool bypassed { bypass.load(std::memory_order_relaxed) };
    delay(left, right, frames, bypassed);

    if (bypassed)
        return;

    if (!m_processing)
    {
        if (!m_plugin->start_processing(m_plugin))
        {
            m_failed = true;
            return;
        }

        m_processing = true;
    }

    // In: stereo as it is, mono as the sum of both sides. Other ports (side chains) stay silent
    if (!m_inputs.empty())
    {
        Port &in { m_inputs.front() };

        if (in.channels == 1)
            for (int i = 0; i < frames; i++)
                in.data[0][size_t(i)] = (left[i] + right[i]) * 0.5f;
        else if (in.channels >= 2)
        {
            memcpy(in.data[0].data(), left, sizeof(float) * size_t(frames));
            memcpy(in.data[1].data(), right, sizeof(float) * size_t(frames));
        }
    }

    // The parameter changes waiting, as events at the start of the block, then the notes
    constexpr uint32_t MaxEvents { 640 };
    union Event { clap_event_header_t header; clap_event_param_value_t param; clap_event_note_t note; clap_event_midi_t midi; };
    struct Events { Event list[MaxEvents]; uint32_t count; } events;
    events.count = 0;
    uint32_t tail { m_queueTail.load(std::memory_order_relaxed) };
    const uint32_t head { m_queueHead.load(std::memory_order_acquire) };

    while (tail != head && events.count < 64)
    {
        const Change &c { m_queue[tail] };
        clap_event_param_value_t &e { events.list[events.count++].param };
        e = {};
        e.header.size = sizeof(e);
        e.header.time = 0;
        e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        e.header.type = CLAP_EVENT_PARAM_VALUE;
        e.param_id = c.id;
        e.cookie = c.cookie;
        e.note_id = -1;
        e.port_index = -1;
        e.channel = -1;
        e.key = -1;
        e.value = c.value;
        tail = (tail + 1) % QueueSize;
    }

    m_queueTail.store(tail, std::memory_order_release);

    // Then automation's (after the user's: it wins while it plays)
    for (int i = 0; i < m_automatedCount && events.count < MaxEvents; i++)
    {
        const Change &c { m_automated[i] };
        clap_event_param_value_t &e { events.list[events.count++].param };
        e = {};
        e.header.size = sizeof(e);
        e.header.time = 0;
        e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        e.header.type = CLAP_EVENT_PARAM_VALUE;
        e.param_id = c.id;
        e.cookie = c.cookie;
        e.note_id = -1;
        e.port_index = -1;
        e.channel = -1;
        e.key = -1;
        e.value = c.value;
    }

    m_automatedCount = 0;

    for (int i = 0; i < midiCount && events.count < MaxEvents; i++)
    {
        clap_event_midi_t &e { events.list[events.count++].midi };
        e = {};
        e.header.size = sizeof(e);
        e.header.time = 0;
        e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        e.header.type = CLAP_EVENT_MIDI;
        e.port_index = 0;
        std::memcpy(e.data, midi[i], 3);
    }

    for (int i = 0; i < noteCount && events.count < MaxEvents; i++)
    {
        const NoteEvent &n { notes[i] };
        clap_event_note_t &e { events.list[events.count++].note };
        e = {};
        e.header.size = sizeof(e);
        e.header.time = uint32_t(std::clamp(n.offset, 0, frames - 1));
        e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        e.header.type = n.velocity > 0 ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF;
        e.note_id = -1;
        e.port_index = 0;
        e.channel = 0;
        e.key = n.key;
        e.velocity = n.velocity > 0 ? double(n.velocity) / 127.0 : 0.0;
    }

    clap_input_events_t in;
    in.ctx = &events;
    in.size = [](const clap_input_events_t *l) { return static_cast<const Events*>(l->ctx)->count; };
    in.get = [](const clap_input_events_t *l, uint32_t i) -> const clap_event_header_t* {
        const auto *e { static_cast<const Events*>(l->ctx) };
        return i < e->count ? &e->list[i].header : nullptr;
    };

    // What the plug-in says back: the user's edits in its interface (views read the values; automation
    // writes them, and leaves the parameter alone while it's held)
    clap_output_events_t out;
    out.ctx = this;
    out.try_push = [](const clap_output_events_t *list, const clap_event_header_t *h) {
        if (h->space_id != CLAP_CORE_EVENT_SPACE_ID)
            return true;

        auto *self { static_cast<PluginInstance*>(list->ctx) };

        if (h->type == CLAP_EVENT_PARAM_VALUE)
        {
            const auto *e { reinterpret_cast<const clap_event_param_value_t*>(h) };
            self->pushEdit({ Edit::Value, e->param_id, e->value });
        }
        else if (h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN || h->type == CLAP_EVENT_PARAM_GESTURE_END)
        {
            const auto *e { reinterpret_cast<const clap_event_param_gesture_t*>(h) };
            self->pushEdit({ h->type == CLAP_EVENT_PARAM_GESTURE_BEGIN ? Edit::Begin : Edit::End, e->param_id, 0.0 });
        }

        return true;
    };

    constexpr size_t MaxPorts { 16 };
    clap_audio_buffer_t inputs[MaxPorts] {}, outputs[MaxPorts] {};
    const size_t inCount { std::min(m_inputs.size(), MaxPorts) }, outCount { std::min(m_outputs.size(), MaxPorts) };

    for (size_t i = 0; i < inCount; i++)
    {
        inputs[i].data32 = m_inputs[i].pointers.data();
        inputs[i].channel_count = m_inputs[i].channels;
    }

    for (size_t i = 0; i < outCount; i++)
    {
        outputs[i].data32 = m_outputs[i].pointers.data();
        outputs[i].channel_count = m_outputs[i].channels;
    }

    clap_process_t p {};
    p.steady_time = -1;
    p.frames_count = uint32_t(frames);
    p.transport = nullptr;
    p.audio_inputs = inputs;
    p.audio_outputs = outputs;
    p.audio_inputs_count = uint32_t(inCount);
    p.audio_outputs_count = uint32_t(outCount);
    p.in_events = &in;
    p.out_events = &out;

    if (m_plugin->process(m_plugin, &p) == CLAP_PROCESS_ERROR)
        return; // The audio passes through as it came

    const Port &o { m_outputs.front() };
    const float *ol { o.data[0].data() }, *or_ { o.channels >= 2 ? o.data[1].data() : o.data[0].data() };

    // The other output ports (a multi-output instrument's), kept for output(): cleaned the same way
    for (size_t port = 1; port < outCount; port++)
        for (auto &channel : m_outputs[port].data)
            for (int i = 0; i < frames; i++)
                if (!std::isfinite(channel[size_t(i)]))
                    channel[size_t(i)] = 0.f;

    m_played = true;

    // A plug-in gone wrong (NaN, infinity) is silenced instead of reaching the speakers
    for (int i = 0; i < frames; i++)
    {
        left[i] = std::isfinite(ol[i]) ? ol[i] : 0.f;
        right[i] = std::isfinite(or_[i]) ? or_[i] : 0.f;
    }
}

}
