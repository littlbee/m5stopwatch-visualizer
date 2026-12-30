// Places a decoded GIF on the round screen with the zoom and position chosen on the upload page.
// Plain C++ without ESP-IDF dependencies, so it can be tested on a computer.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace badge {

class GifScaler {
public:
    static constexpr int Size = 466;

    // background in native RGB565
    void setup(int width, int height, float scale, float x, float y, uint16_t background)
    {
        _width = width, _height = height;
        _scale      = std::clamp(scale, 0.02f, 100.0f);
        _x = x, _y = y;
        _background = background;
        // Small pixel art stays crisp, everything else is smoothed.
        _smooth = !(std::fabs(_scale - 1.0f) < 0.005f || (_scale >= 3.0f && std::max(width, height) <= 160));
        _columns.resize(Size);
        _first = Size, _last = 0;
        for (int i = 0; i < Size; ++i) {
            _columns[i] = locate(i, _x, _width);
            if (_columns[i].index >= 0) _first = std::min(_first, i), _last = i + 1;
        }
        for (auto& line : _lines) line.pixels.resize(Size);
        forget();
    }

    // Must be called whenever the source image changed.
    void forget()
    {
        for (auto& line : _lines) line.row = -1;
    }

    // Screen rows that show the given rows of the GIF.
    void affected_rows(int top, int bottom, int& first, int& last) const
    {
        first = std::clamp(int(std::floor(_y + (top - 1) * _scale)) - 1, 0, Size);
        last  = std::clamp(int(std::ceil(_y + (bottom + 1) * _scale)) + 1, first, Size);
    }

    // Writes one screen row in native RGB565. stride in pixels.
    void render_row(const uint16_t* source, int stride, int y, uint16_t* out)
    {
        const Position row = locate(y, _y, _height);
        if (row.index < 0 || _first >= _last) {
            std::fill(out, out + Size, _background);
            return;
        }
        std::fill(out, out + _first, _background);
        std::fill(out + _last, out + Size, _background);
        if (!_smooth) {
            const uint16_t* line = source + row.index * stride;
            for (int x = _first; x < _last; ++x) out[x] = line[_columns[x].index];
            return;
        }
        const auto& upper = stretched(source, stride, row.index);
        const auto& lower = stretched(source, stride, std::min(row.index + 1, _height - 1));
        const uint32_t w  = row.weight;
        for (int x = _first; x < _last; ++x) {
            const uint32_t a = upper[x], b = lower[x];
            const uint32_t c = (a + (((b - a) * w) >> 5)) & 0x07E0F81Fu;
            out[x]           = uint16_t(c | (c >> 16));
        }
    }

private:
    struct Position {
        int16_t index  = -1;  // -1 = outside of the image
        uint8_t weight = 0;   // 0..31 share of the next pixel
    };
    struct Line {
        int row = -1;
        std::vector<uint32_t> pixels;
    };

    Position locate(int screen, float offset, int length) const
    {
        const float edge = (screen + 0.5f - offset) / _scale;
        if (edge < 0.0f || edge >= length) return {};
        if (!_smooth) return {int16_t(edge), 0};
        const float center = std::max(0.0f, edge - 0.5f);
        const int index    = std::min(int(center), length - 1);
        return {int16_t(index), uint8_t(std::min(31.0f, (center - index) * 32.0f))};
    }

    // A source row stretched to the screen width. Two rows are kept, neighbouring screen rows need the same ones.
    const std::vector<uint32_t>& stretched(const uint16_t* source, int stride, int row)
    {
        if (_lines[0].row == row) return _lines[0].pixels;
        if (_lines[1].row == row) return _lines[1].pixels;
        // Replace the older one, rows are requested from top to bottom.
        Line& line           = _lines[0].row < _lines[1].row ? _lines[0] : _lines[1];
        line.row             = row;
        const uint16_t* from = source + row * stride;
        const auto expand    = [](uint32_t c) { return (c | (c << 16)) & 0x07E0F81Fu; };
        for (int x = _first; x < _last; ++x) {
            const auto column = _columns[x];
            const uint32_t a  = expand(from[column.index]);
            const uint32_t b  = expand(from[std::min(column.index + 1, _width - 1)]);
            line.pixels[x]    = (a + (((b - a) * column.weight) >> 5)) & 0x07E0F81Fu;
        }
        return line.pixels;
    }

    int _width = 0, _height = 0;
    float _scale = 1, _x = 0, _y = 0;
    uint16_t _background = 0;
    bool _smooth         = false;
    int _first = 0, _last = 0;
    std::vector<Position> _columns;
    Line _lines[2];
};

}  // namespace badge
