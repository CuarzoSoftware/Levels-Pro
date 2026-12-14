#include <Audio/MidiInput.h>
#include <algorithm>
#include <cstring>
#include <pipewire/pipewire.h>
#include <pipewire/filter.h>
#include <spa/control/control.h>
#include <spa/control/ump-utils.h>
#include <spa/pod/iter.h>
#include <spa/utils/dict.h>
#include <type_traits>

namespace LV
{

// PipeWire 1.6 changed spa_ump_to_midi to (const uint32_t **ump, size_t *size, midi, max, uint64_t *state),
// 1.4 has (uint32_t *ump, size_t size, midi, max): call whichever the headers declare
template<class F>
static int UmpToMidi(F convert, uint32_t *ump, size_t size, uint8_t *midi, size_t max) noexcept
{
    if constexpr (std::is_invocable_v<F, const uint32_t**, size_t*, uint8_t*, size_t, uint64_t*>)
    {
        const uint32_t *in { ump };
        uint64_t state { 0 };
        return convert(&in, &size, midi, max, &state);
    }
    else
        return convert(ump, size, midi, max);
}

struct MidiInput::Hooks
{
    MidiInput *self { nullptr };
    spa_hook registry {}, filter {};

    static void Process(void *data, spa_io_position *)
    {
        MidiInput &in { *static_cast<MidiInput*>(data) };
        pw_buffer *b { pw_filter_dequeue_buffer(in.m_port) };

        if (!b)
            return;

        spa_data &d { b->buffer->datas[0] };

        if (d.data && d.chunk)
        {
            auto *pod { static_cast<spa_pod*>(spa_pod_from_data(d.data, d.maxsize, d.chunk->offset, d.chunk->size)) };

            if (pod && spa_pod_is_sequence(pod))
            {
                spa_pod_control *c;

                SPA_POD_SEQUENCE_FOREACH(reinterpret_cast<spa_pod_sequence*>(pod), c)
                {
                    auto *body { static_cast<uint8_t*>(SPA_POD_BODY(&c->value)) };
                    const uint32_t size { SPA_POD_BODY_SIZE(&c->value) };

                    if (c->type == SPA_CONTROL_UMP)
                    {
                        // Universal MIDI Packets (what PipeWire carries since 1.4), back to MIDI 1.0
                        auto *ump { reinterpret_cast<uint32_t*>(body) };
                        size_t words { size / 4 };

                        while (words > 0)
                        {
                            const size_t n { spa_ump_message_size(uint8_t(ump[0] >> 28)) };

                            if (n == 0 || n > words)
                                break;

                            uint8_t midi[16];
                            const int m { UmpToMidi(spa_ump_to_midi, ump, n * 4, midi, sizeof(midi)) };

                            if (m > 0)
                                in.push(midi, m);

                            ump += n;
                            words -= n;
                        }
                    }
                    else if (c->type == SPA_CONTROL_Midi)
                        in.push(body, int(size));
                }
            }
        }

        pw_filter_queue_buffer(in.m_port, b);
    }

    static void State(void *data, pw_filter_state, pw_filter_state state, const char *)
    {
        // Its node has an id now: the sources can be linked to it
        if (state == PW_FILTER_STATE_PAUSED || state == PW_FILTER_STATE_STREAMING)
            static_cast<MidiInput*>(data)->relink();
    }

    static void Global(void *data, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props)
    {
        MidiInput &in { *static_cast<MidiInput*>(data) };

        if (!props)
            return;

        const auto get { [props](const char *key) -> std::string {
            const char *value { spa_dict_lookup(props, key) };
            return value ? value : "";
        } };

        if (std::strcmp(type, PW_TYPE_INTERFACE_Node) == 0)
        {
            in.m_nodes[id] = { get(PW_KEY_NODE_NAME), get(PW_KEY_NODE_DESCRIPTION), get(PW_KEY_MEDIA_CLASS) };
            return;
        }

        if (std::strcmp(type, PW_TYPE_INTERFACE_Port) != 0)
            return;

        const std::string format { get(PW_KEY_FORMAT_DSP) };

        if (format.find("midi") == std::string::npos && format.find("UMP") == std::string::npos)
            return;

        Port port;
        port.node = uint32_t(std::strtoul(get(PW_KEY_NODE_ID).c_str(), nullptr, 10));
        port.name = get(PW_KEY_PORT_NAME);
        port.output = get(PW_KEY_PORT_DIRECTION) == "out";
        port.midi = true;
        in.m_ports[id] = port;

        if (port.output)
            in.m_serial.fetch_add(1, std::memory_order_relaxed);

        in.relink();
    }

    static void GlobalRemove(void *data, uint32_t id)
    {
        MidiInput &in { *static_cast<MidiInput*>(data) };
        in.m_nodes.erase(id);

        if (auto port { in.m_ports.find(id) }; port != in.m_ports.end())
        {
            if (port->second.output)
                in.m_serial.fetch_add(1, std::memory_order_relaxed);

            in.m_ports.erase(port);
        }

        // Its link went with it
        if (auto link { in.m_links.find(id) }; link != in.m_links.end())
        {
            pw_proxy_destroy(link->second);
            in.m_links.erase(link);
        }
    }

    static pw_filter_events FilterEvents()
    {
        pw_filter_events events {};
        events.version = PW_VERSION_FILTER_EVENTS;
        events.state_changed = &State;
        events.process = &Process;
        return events;
    }

    static pw_registry_events RegistryEvents()
    {
        pw_registry_events events {};
        events.version = PW_VERSION_REGISTRY_EVENTS;
        events.global = &Global;
        events.global_remove = &GlobalRemove;
        return events;
    }
};

bool MidiInput::start() noexcept
{
    static const pw_filter_events Filter { Hooks::FilterEvents() };
    static const pw_registry_events Registry { Hooks::RegistryEvents() };

    stop();
    pw_init(nullptr, nullptr);

    m_hooks = new Hooks;
    m_hooks->self = this;
    m_loop = pw_thread_loop_new("levels-midi", nullptr);

    if (!m_loop)
    {
        stop();
        return false;
    }

    m_context = pw_context_new(pw_thread_loop_get_loop(m_loop), nullptr, 0);

    if (!m_context)
    {
        stop();
        return false;
    }

    pw_thread_loop_lock(m_loop);
    m_core = pw_context_connect(m_context, nullptr, 0);
    bool ok { m_core != nullptr };

    if (ok)
    {
        m_registry = pw_core_get_registry(m_core, PW_VERSION_REGISTRY, 0);
        pw_registry_add_listener(m_registry, &m_hooks->registry, &Registry, this);

        // It links its sources itself: the session manager leaves it alone
        m_filter = pw_filter_new(m_core, "Levels Pro MIDI In", pw_properties_new(
            PW_KEY_MEDIA_TYPE, "Midi",
            PW_KEY_MEDIA_ROLE, "Production",
            PW_KEY_NODE_AUTOCONNECT, "false",
            PW_KEY_APP_NAME, "Levels Pro",
            PW_KEY_APP_ID, "org.cuarzo.LevelsPro",
            PW_KEY_NODE_NAME, "Levels Pro MIDI In",
            PW_KEY_NODE_DESCRIPTION, "Levels Pro MIDI In",
            nullptr));
        ok = m_filter != nullptr;
    }

    if (ok)
    {
        pw_filter_add_listener(m_filter, &m_hooks->filter, &Filter, this);
        m_port = pw_filter_add_port(m_filter, PW_DIRECTION_INPUT, PW_FILTER_PORT_FLAG_MAP_BUFFERS, sizeof(uint64_t),
            pw_properties_new(PW_KEY_FORMAT_DSP, "8 bit raw midi", PW_KEY_PORT_NAME, "input", nullptr), nullptr, 0);
        ok = m_port && pw_filter_connect(m_filter, PW_FILTER_FLAG_RT_PROCESS, nullptr, 0) >= 0;
    }

    pw_thread_loop_unlock(m_loop);

    if (ok)
        ok = pw_thread_loop_start(m_loop) >= 0;

    if (!ok)
        stop();

    return ok;
}

void MidiInput::stop() noexcept
{
    if (m_loop)
    {
        pw_thread_loop_lock(m_loop);

        for (auto &[port, link] : m_links)
            pw_proxy_destroy(link);

        m_links.clear();

        if (m_filter)
            pw_filter_destroy(m_filter);

        if (m_registry)
        {
            spa_hook_remove(&m_hooks->registry);
            pw_proxy_destroy(reinterpret_cast<pw_proxy*>(m_registry));
        }

        if (m_core)
            pw_core_disconnect(m_core);

        pw_thread_loop_unlock(m_loop);
        pw_thread_loop_stop(m_loop);
    }

    if (m_context)
        pw_context_destroy(m_context);

    if (m_loop)
        pw_thread_loop_destroy(m_loop);

    delete m_hooks;
    m_hooks = nullptr;
    m_filter = nullptr;
    m_port = nullptr;
    m_registry = nullptr;
    m_core = nullptr;
    m_context = nullptr;
    m_loop = nullptr;
    m_nodes.clear();
    m_ports.clear();
}

std::vector<MidiInput::Source> MidiInput::sources() const
{
    std::vector<Source> list;

    if (!m_loop)
        return list;

    pw_thread_loop_lock(m_loop);
    const uint32_t own { m_filter ? pw_filter_get_node_id(m_filter) : SPA_ID_INVALID };

    for (const auto &[id, port] : m_ports)
    {
        if (!port.output || port.node == own)
            continue;

        const std::string name { sourceName(port) };

        if (std::none_of(list.begin(), list.end(), [&](const Source &s){ return s.name == name; }))
            list.push_back({ name, !m_disabled.contains(name) });
    }

    pw_thread_loop_unlock(m_loop);
    std::sort(list.begin(), list.end(), [](const Source &a, const Source &b){ return a.name < b.name; });
    return list;
}

void MidiInput::setDisabled(const std::set<std::string> &names) noexcept
{
    if (!m_loop)
    {
        m_disabled = names;
        return;
    }

    pw_thread_loop_lock(m_loop);
    m_disabled = names;
    relink();
    pw_thread_loop_unlock(m_loop);
}

int MidiInput::read(MidiMessage *out, int max) noexcept
{
    const uint32_t write { m_write.load(std::memory_order_acquire) };
    uint32_t read { m_read.load(std::memory_order_relaxed) };
    int n { 0 };

    while (read != write && n < max)
        out[n++] = m_ring[read++ % RingSize];

    m_read.store(read, std::memory_order_release);
    return n;
}

void MidiInput::push(const uint8_t *midi, int size) noexcept
{
    if (size < 1 || midi[0] < 0x80 || midi[0] >= 0xF0)
        return; // Sysex, system messages, or a running status (PipeWire sends whole messages)

    const uint8_t type { uint8_t(midi[0] & 0xF0) };
    const int length { type == 0xC0 || type == 0xD0 ? 2 : 3 };

    if (size < length)
        return;

    const uint32_t write { m_write.load(std::memory_order_relaxed) };

    if (write - m_read.load(std::memory_order_acquire) >= RingSize)
        return; // Nobody's reading

    m_ring[write % RingSize] = { midi[0], uint8_t(midi[1] & 0x7F), length == 3 ? uint8_t(midi[2] & 0x7F) : uint8_t(0) };
    m_write.store(write + 1, std::memory_order_release);
}

std::string MidiInput::sourceName(const Port &port) const
{
    // The MIDI bridge's ports are the ALSA devices': "Digital Piano MIDI 1 (capture)"
    static constexpr std::string_view Capture { " (capture)" };

    if (port.name.size() > Capture.size() && port.name.ends_with(Capture))
        return port.name.substr(0, port.name.size() - Capture.size());

    const auto node { m_nodes.find(port.node) };

    if (node == m_nodes.end())
        return port.name;

    const std::string &owner { node->second.description.empty() ? node->second.name : node->second.description };
    return owner.empty() ? port.name : owner;
}

void MidiInput::relink() noexcept
{
    if (!m_filter || !m_core)
        return;

    const uint32_t own { pw_filter_get_node_id(m_filter) };

    if (own == SPA_ID_INVALID)
        return;

    uint32_t input { SPA_ID_INVALID };

    for (const auto &[id, port] : m_ports)
        if (!port.output && port.node == own)
            input = id;

    if (input == SPA_ID_INVALID)
        return;

    for (const auto &[id, port] : m_ports)
    {
        if (!port.output || port.node == own)
            continue;

        const bool wanted { !m_disabled.contains(sourceName(port)) };
        const auto link { m_links.find(id) };

        if (wanted && link == m_links.end())
        {
            pw_properties *props { pw_properties_new(PW_KEY_OBJECT_LINGER, "false", nullptr) };
            pw_properties_setf(props, PW_KEY_LINK_OUTPUT_NODE, "%u", port.node);
            pw_properties_setf(props, PW_KEY_LINK_OUTPUT_PORT, "%u", id);
            pw_properties_setf(props, PW_KEY_LINK_INPUT_NODE, "%u", own);
            pw_properties_setf(props, PW_KEY_LINK_INPUT_PORT, "%u", input);

            auto *proxy { static_cast<pw_proxy*>(pw_core_create_object(m_core, "link-factory",
                PW_TYPE_INTERFACE_Link, PW_VERSION_LINK, &props->dict, 0)) };
            pw_properties_free(props);

            if (proxy)
                m_links[id] = proxy;
        }
        else if (!wanted && link != m_links.end())
        {
            pw_proxy_destroy(link->second);
            m_links.erase(link);
        }
    }
}

}
