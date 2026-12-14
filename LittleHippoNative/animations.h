#pragma once

#include <array>
#include <span>

struct Frame {
    int resource;
    unsigned milliseconds;
};

using Clip = std::span<const Frame>;
using Playlist = std::span<const Clip>;

namespace Moves {
    constexpr int Resource(int row, int column) { return 100 + row * 8 + column; }

    template <size_t Count>
    constexpr auto Row(int row, const std::array<unsigned, Count>& durations) {
        std::array<Frame, Count> frames{};
        for (size_t index = 0; index < Count; ++index) {
            frames[index] = {Resource(row, static_cast<int>(index)), durations[index]};
        }
        return frames;
    }

    inline constexpr auto idle = Row(0, std::array{280u, 110u, 110u, 140u, 140u, 320u});
    inline constexpr auto gait = std::array{105u, 105u, 105u, 105u, 105u, 105u, 105u, 105u};
    inline constexpr auto right = Row(1, gait);
    inline constexpr auto left = Row(2, gait);
    inline constexpr auto wave = Row(3, std::array{140u, 160u, 200u, 160u});
    inline constexpr auto jump = Row(4, std::array{140u, 140u, 140u, 140u, 280u});
    inline constexpr auto roll = Row(5, std::array{140u, 160u, 170u, 300u, 170u, 160u, 160u, 240u});
    inline constexpr auto clasp = Row(6, std::array{150u, 150u, 150u, 150u, 150u, 260u});
    inline constexpr auto work = Row(7, std::array{120u, 120u, 120u, 120u, 120u, 220u});
    inline constexpr auto check = Row(8, std::array{150u, 150u, 150u, 150u, 150u, 280u});
    inline constexpr auto lookTiming = std::array{120u, 120u, 120u, 120u, 120u, 120u, 120u, 120u};
    inline constexpr auto lookA = Row(9, lookTiming);
    inline constexpr auto lookB = Row(10, lookTiming);
    inline constexpr auto rub = Row(11, std::array{140u, 140u, 180u, 180u, 140u, 220u});
    inline constexpr auto stretch = Row(12, std::array{150u, 170u, 230u, 260u, 170u, 220u});
    inline constexpr auto sleep = Row(13, std::array{520u, 330u, 440u, 610u, 440u, 480u});
    inline constexpr auto typing = std::array{
        Frame{Resource(14, 0), 430}, Frame{Resource(14, 1), 160}, Frame{Resource(14, 2), 170},
        Frame{Resource(14, 3), 160}, Frame{Resource(14, 4), 205}, Frame{Resource(14, 2), 330},
        Frame{Resource(14, 1), 140}, Frame{Resource(14, 2), 150}, Frame{Resource(14, 3), 155},
        Frame{Resource(14, 4), 220}, Frame{Resource(14, 6), 100}, Frame{Resource(14, 7), 660},
        Frame{Resource(14, 6), 130}, Frame{Resource(14, 5), 170}};
    inline constexpr auto lieDown = Row(5, std::array{110u, 160u, 180u});
    inline constexpr auto wakeUp = std::array{Frame{Resource(5, 2), 130}, Frame{Resource(5, 1), 140},
                                               Frame{Resource(5, 0), 140}};

    inline constexpr auto Idle = std::array{Clip{idle}};
    inline constexpr auto Left = std::array{Clip{left}};
    inline constexpr auto Right = std::array{Clip{right}};
    inline constexpr auto Wave = std::array{Clip{wave}};
    inline constexpr auto Greet = std::array{Clip{wave}, Clip{roll}};
    inline constexpr auto Jump = std::array{Clip{jump}};
    inline constexpr auto Rub = std::array{Clip{rub}};
    inline constexpr auto Stretch = std::array{Clip{stretch}};
    inline constexpr auto LieDown = std::array{Clip{lieDown}};
    inline constexpr auto Sleep = std::array{Clip{sleep}};
    inline constexpr auto Typing = std::array{Clip{typing}};
    inline constexpr auto WakeUp = std::array{Clip{wakeUp}};
    inline constexpr auto Showcase = std::array{Clip{wave}, Clip{roll}, Clip{jump}, Clip{rub},
        Clip{stretch}, Clip{lieDown}, Clip{sleep}, Clip{wakeUp}, Clip{left}, Clip{right},
        Clip{clasp}, Clip{work}, Clip{typing}, Clip{check}, Clip{lookA}, Clip{lookB}};
}
