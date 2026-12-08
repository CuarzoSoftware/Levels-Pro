#ifndef LV_MIDIINPUT_H
#define LV_MIDIINPUT_H

#include <atomic>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

struct pw_thread_loop;
struct pw_context;
struct pw_core;
struct pw_registry;
struct pw_filter;
struct pw_proxy;

namespace LV
{

/// A MIDI 1.0 channel message (note on/off, control change…): sysex and system messages are left out.
struct MidiMessage
{
    uint8_t status { 0 }, data1 { 0 }, data2 { 0 };
};

/**
 * @brief The MIDI keyboards and controllers, merged into one input, as Logic does with its MIDI
 *        inputs: a PipeWire filter with a MIDI port, linked to every MIDI source in the graph (the
 *        ALSA devices PipeWire's MIDI bridge shows, Bluetooth MIDI, other apps), those plugged in
 *        later too.
 *
 * Its messages wait in a lock free ring until read() takes them: the audio thread does, at the
 * start of each buffer, so notes are played on the next buffer rendered.
 */
class MidiInput
{
public:
    MidiInput() noexcept = default;
    ~MidiInput() noexcept { stop(); }

    MidiInput(const MidiInput&) = delete;
    MidiInput &operator=(const MidiInput&) = delete;

    /// Connects to PipeWire (it runs its own thread). False if it can't.
    bool start() noexcept;
    void stop() noexcept;
    bool running() const noexcept { return m_loop != nullptr; }

    /* -------------------------------------- Main thread ---------------------------------------- */

    /// A MIDI source in the graph.
    struct Source
    {
        std::string name;    ///< What the user sees: "Digital Piano MIDI 1"
        bool enabled { true };
    };

    /// The MIDI sources there are now, by name.
    std::vector<Source> sources() const;

    /// Changes each time a source appears or goes away (to know when to ask sources() again).
    uint32_t serial() const noexcept { return m_serial.load(std::memory_order_relaxed); }

    /// The sources (by name) that aren't listened to: the others are.
    void setDisabled(const std::set<std::string> &names) noexcept;

    /* ----------------------------------- One consumer thread ----------------------------------- */

    /// Takes up to @p max messages, oldest first. Returns how many.
    int read(MidiMessage *out, int max) noexcept;

private:
    struct Node { std::string name, description, mediaClass; };
    struct Port
    {
        uint32_t node { 0 };
        std::string name;
        bool output { false }, midi { false };
    };

    void push(const uint8_t *midi, int size) noexcept;

    // PipeWire's thread (or with the loop locked)
    std::string sourceName(const Port &port) const;
    void relink() noexcept;

    pw_thread_loop *m_loop { nullptr };
    pw_context *m_context { nullptr };
    pw_core *m_core { nullptr };
    pw_registry *m_registry { nullptr };
    pw_filter *m_filter { nullptr };
    void *m_port { nullptr };
    struct Hooks; // PipeWire's listeners and callbacks
    friend struct Hooks;
    Hooks *m_hooks { nullptr };

    std::map<uint32_t, Node> m_nodes;
    std::map<uint32_t, Port> m_ports;
    std::map<uint32_t, pw_proxy*> m_links; // MIDI source port → its link to ours
    std::set<std::string> m_disabled;
    std::atomic<uint32_t> m_serial { 0 };

    // Messages: written by the filter's thread, read by one other
    static constexpr uint32_t RingSize { 1024 };
    MidiMessage m_ring[RingSize];
    std::atomic<uint32_t> m_write { 0 }, m_read { 0 };
};

}

#endif
