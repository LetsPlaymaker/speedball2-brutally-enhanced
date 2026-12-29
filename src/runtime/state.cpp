// Save states: the complete machine (CPU, chip RAM, custom chips, CIAs, audio)
// as one binary blob. The save disk is deliberately not part of it, so loading
// a state never undoes league or cup progress written to disk.
#include "amiga.h"

#include <cstring>
#include <type_traits>

namespace amiga {

namespace {

constexpr char kMagic[4] = {'S', 'B', '2', 'S'};
constexpr uint32_t kVersion = 1;

struct Writer {
    std::vector<uint8_t>& out;
    template <typename T> void pod(const T& v) {
        static_assert(std::is_trivially_copyable<T>::value, "pod only");
        const auto* p = reinterpret_cast<const uint8_t*>(&v);
        out.insert(out.end(), p, p + sizeof(T));
    }
    void bytes(const std::vector<uint8_t>& v) {
        pod(uint32_t(v.size()));
        out.insert(out.end(), v.begin(), v.end());
    }
};

struct Reader {
    const std::vector<uint8_t>& in;
    size_t pos = 0;
    bool ok = true;
    template <typename T> void pod(T& v) {
        static_assert(std::is_trivially_copyable<T>::value, "pod only");
        if (pos + sizeof(T) > in.size()) { ok = false; return; }
        std::memcpy(&v, in.data() + pos, sizeof(T));
        pos += sizeof(T);
    }
    void bytes(std::vector<uint8_t>& v) {
        uint32_t n = 0;
        pod(n);
        if (!ok || pos + n > in.size() || n != v.size()) { ok = false; return; }
        std::memcpy(v.data(), in.data() + pos, n);
        pos += n;
    }
};

} // namespace

// Fields shared by save and load, in order.
template <typename IO> void Machine::state_fields(IO& io) {
    io.pod(cpu);
    io.bytes(ram);
    io.pod(frame_start);
    io.pod(frame);
    io.pod(regs_);
    io.pod(dmacon_); io.pod(intena_); io.pod(intreq_); io.pod(adkcon_);
    io.pod(bzero_);
    io.pod(blit_end_);
    io.pod(blit_irq_pending_);
    io.pod(cia_a_); io.pod(cia_b_);
    io.pod(cia_cycles_);
    io.pod(kbd_ack_);
    io.pod(next_key_cycle_);
    io.pod(aud_);
    io.pod(audio_cycles_);
    io.pod(audio_frac_);
    io.pod(audio_last_);
    io.pod(filters_);
}

std::vector<uint8_t> Machine::save_state(uint32_t game_id) {
    std::vector<uint8_t> out;
    Writer w{out};
    w.pod(kMagic);
    w.pod(kVersion);
    w.pod(uint32_t(sizeof(m68k::Cpu)));
    w.pod(game_id);
    state_fields(w);
    return out;
}

bool Machine::load_state(const std::vector<uint8_t>& data, uint32_t game_id) {
    Reader r{data};
    char magic[4] = {};
    uint32_t version = 0, cpu_size = 0, id = 0;
    r.pod(magic);
    r.pod(version);
    r.pod(cpu_size);
    r.pod(id);
    if (!r.ok || std::memcmp(magic, kMagic, 4) != 0 || version != kVersion || cpu_size != sizeof(m68k::Cpu) ||
        id != game_id)
        return false;
    // All fields have a fixed size: a file of the wrong size is rejected before
    // anything is touched, so a damaged file leaves the running game alone.
    if (data.size() != save_state(game_id).size()) return false;
    state_fields(r);
    if (!r.ok) return false;
    cpu.ram = ram.data();
    cpu.machine = this;
    input.keys.clear();
    audio_out.clear();
    return true;
}

} // namespace amiga
