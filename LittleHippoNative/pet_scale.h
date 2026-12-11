#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

namespace PetScale {
    using Value = std::uint32_t;

    inline constexpr Value UnitsPerPercent = 100;
    inline constexpr Value Default = 100 * UnitsPerPercent;
    inline constexpr Value Minimum = 1;
    inline constexpr Value Maximum = std::numeric_limits<Value>::max();
    inline constexpr Value Preview = 2 * Default;

    constexpr Value Step(Value scale, int direction) {
        scale = std::max(scale, Minimum);
        if (direction > 0) return scale + std::min(Maximum - scale, UnitsPerPercent);
        if (direction < 0) return scale - std::min(scale - Minimum, UnitsPerPercent);
        return scale;
    }

    template<class Char>
    constexpr std::optional<Value> Parse(std::basic_string_view<Char> text) {
        constexpr auto whitespace = [](Char ch) {
            return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
        };
        while (!text.empty() && whitespace(text.front())) text.remove_prefix(1);
        while (!text.empty() && whitespace(text.back())) text.remove_suffix(1);
        if (!text.empty() && text.back() == '%') {
            text.remove_suffix(1);
            while (!text.empty() && whitespace(text.back())) text.remove_suffix(1);
        }
        if (!text.empty() && text.front() == '+') text.remove_prefix(1);

        std::uint64_t whole = 0;
        Value fraction = 0;
        unsigned fractionDigits = 0;
        bool decimal = false;
        for (const Char ch : text) {
            if (!decimal && (ch == '.' || ch == ',')) {
                decimal = true;
            } else if (ch < '0' || ch > '9') {
                return std::nullopt;
            } else if (decimal) {
                if (++fractionDigits > 2) return std::nullopt;
                fraction = fraction * 10 + static_cast<Value>(ch - '0');
            } else {
                whole = whole * 10 + static_cast<Value>(ch - '0');
                if (whole > Maximum / UnitsPerPercent) return std::nullopt;
            }
        }
        if (decimal && !fractionDigits) return std::nullopt;
        if (fractionDigits == 1) fraction *= 10;
        const auto scale = whole * UnitsPerPercent + fraction;
        if (scale < Minimum || scale > Maximum) return std::nullopt;
        return static_cast<Value>(scale);
    }

    template<class Char>
    struct Formatted {
        std::array<Char, 16> buffer{};
        constexpr const Char* c_str() const { return buffer.data(); }
    };

    template<class Char = char>
    constexpr Formatted<Char> Format(Value scale) {
        Formatted<Char> result;
        auto whole = scale / UnitsPerPercent;
        const auto fraction = scale % UnitsPerPercent;
        std::size_t count = 0;
        do {
            result.buffer[count++] = static_cast<Char>('0' + whole % 10);
            whole /= 10;
        } while (whole);
        std::reverse(result.buffer.begin(), result.buffer.begin() + count);
        if (fraction) {
            result.buffer[count++] = '.';
            result.buffer[count++] = static_cast<Char>('0' + fraction / 10);
            if (fraction % 10) result.buffer[count] = static_cast<Char>('0' + fraction % 10);
        }
        return result;
    }

    struct Size {
        double width;
        double height;
    };

    inline Size Dimensions(Value scale, double widthAt100, double heightAt100, double maxWidth, double maxHeight) {
        if (scale < Minimum || widthAt100 <= 0 || heightAt100 <= 0 || maxWidth < 1 || maxHeight < 1) return {};
        const auto factor = std::min({static_cast<double>(scale) / Default, maxWidth / widthAt100, maxHeight / heightAt100});
        return {std::clamp(widthAt100 * factor, 1.0, maxWidth), std::clamp(heightAt100 * factor, 1.0, maxHeight)};
    }
}
