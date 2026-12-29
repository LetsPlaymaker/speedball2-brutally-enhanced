// Goal highlights (both modes): the last seconds of the picture are kept in memory;
// after a goal (or on request) they are written as an animated GIF into the data
// folder. Only the picture is recorded, the game itself is not touched.
#pragma once

#include <cstdint>
#include <deque>
#include <filesystem>
#include <string>
#include <vector>

namespace sb2 {

class HighlightRecorder {
public:
    // Keeps `seconds` of picture at 25 frames/s (every second Amiga frame).
    explicit HighlightRecorder(int seconds = 8) : max_frames_(seconds * 25) {}

    // Every emulated frame: the game's 320x200 picture (0x00RRGGBB, `pitch` in pixels).
    void push(const uint32_t* rgb, int pitch);
    // Drop everything (state loaded, rewind).
    void clear() { frames_.clear(); odd_ = false; }

    // Writes the frames held now (the newest `seconds`, 0 = all) as GIF to `path` on a
    // background thread. False if there is nothing to write.
    bool save(const std::filesystem::path& path, int seconds = 0);

    // Encodes 12-bit colour frames (0x0RGB) of w x h as an animated GIF (exposed for tests).
    static std::vector<uint8_t> encode_gif(const std::vector<std::vector<uint16_t>>& frames, int w, int h,
                                           int delay_cs);

private:
    size_t max_frames_;
    bool odd_ = false;
    std::deque<std::vector<uint16_t>> frames_;
};

} // namespace sb2
