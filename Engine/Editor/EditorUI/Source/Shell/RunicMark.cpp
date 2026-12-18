// The editor's mark (RunicMark.hpp) as RGBA pixels: the rounded square in Monokai's green, the R in Stone's dark base.

#include "Shell/RunicMark.hpp"

#include <vector>

namespace Runic::EditorUI::Detail {

namespace {

constexpr std::uint32_t kCornerRadiusPx = 14;
constexpr std::uint32_t kLetterCellPx = 6; // one cell of the 5 × 7 letter
constexpr std::uint8_t kOpaque = 255;
constexpr std::uint8_t kClear = 0;
constexpr std::array<std::uint8_t, 3> kGreen = {0xA9, 0xDC, 0x76}; // Monokai's green
constexpr std::array<std::uint8_t, 3> kDark = {0x25, 0x28, 0x2D};  // Stone's dark base
constexpr std::uint32_t kRgba = 4;
constexpr std::size_t kAlphaChannel = 3;

bool InsideRoundedSquare(std::uint32_t x, std::uint32_t y) {
    const auto distance = [](std::uint32_t v) -> std::uint32_t {
        if (v < kCornerRadiusPx) {
            return kCornerRadiusPx - v;
        }
        if (v >= kMarkIconPx - kCornerRadiusPx) {
            return v - (kMarkIconPx - kCornerRadiusPx - 1);
        }
        return 0;
    };
    const std::uint32_t dx = distance(x);
    const std::uint32_t dy = distance(y);
    return dx * dx + dy * dy <= kCornerRadiusPx * kCornerRadiusPx;
}

bool InsideLetter(std::uint32_t x, std::uint32_t y) {
    const std::uint32_t left = (kMarkIconPx - kMarkLetterColumns * kLetterCellPx) / 2;
    const std::uint32_t top = (kMarkIconPx - kMarkLetterRows * kLetterCellPx) / 2;
    if (x < left || y < top) {
        return false;
    }
    const std::uint32_t column = (x - left) / kLetterCellPx;
    const std::uint32_t row = (y - top) / kLetterCellPx;
    return column < kMarkLetterColumns && row < kMarkLetterRows && kMarkLetter[row][column] == '#';
}

} // namespace

Window::IconImage RunicMarkIcon() {
    static const std::vector<std::uint8_t> pixels = [] {
        std::vector<std::uint8_t> rgba(std::size_t{kMarkIconPx} * kMarkIconPx * kRgba, kClear);
        for (std::uint32_t y = 0; y < kMarkIconPx; ++y) {
            for (std::uint32_t x = 0; x < kMarkIconPx; ++x) {
                if (!InsideRoundedSquare(x, y)) {
                    continue;
                }
                const std::array<std::uint8_t, 3> &color = InsideLetter(x, y) ? kDark : kGreen;
                std::uint8_t *pixel = &rgba[(std::size_t{y} * kMarkIconPx + x) * kRgba];
                for (std::size_t c = 0; c < color.size(); ++c) {
                    pixel[c] = color[c];
                }
                pixel[kAlphaChannel] = kOpaque;
            }
        }
        return rgba;
    }();
    return {kMarkIconPx, kMarkIconPx, pixels};
}

} // namespace Runic::EditorUI::Detail
