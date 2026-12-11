#include "input.h"

#include <algorithm>
#include <cmath>

Stroke PetStrokes::Move(double x, double y, std::uint64_t now) {
    if (Up(x, y, now)) {
        Reset();
        return Stroke::Up;
    }
    if (Rub(x, y, now)) {
        Reset();
        return Stroke::Rub;
    }
    return Stroke::None;
}

void PetStrokes::Reset() {
    inBelly_ = false;
    rising_ = false;
}

bool PetStrokes::Rub(double x, double y, std::uint64_t now) {
    const auto relativeX = (x - 96) / 33;
    const auto relativeY = (y - 151) / 27;
    if (relativeX * relativeX + relativeY * relativeY > 1) {
        inBelly_ = false;
        return false;
    }
    if (!inBelly_ || now - lastRubTime_ > 750) {
        inBelly_ = true;
        rubX_ = lastRubX_ = x;
        lastRubTime_ = now;
        rubDirection_ = 0;
        return false;
    }

    if (std::abs(x - lastRubX_) >= 1.5) {
        lastRubX_ = x;
        lastRubTime_ = now;
    }

    constexpr double minimumStroke = 9;
    if (!rubDirection_) {
        if (x - rubX_ >= minimumStroke) rubDirection_ = 1;
        else if (rubX_ - x >= minimumStroke) rubDirection_ = -1;
        else return false;
        rubX_ = x;
    }

    // Use the farthest point reached so that small corrections do not reset a stroke.
    if ((x - rubX_) * rubDirection_ > 0) rubX_ = x;
    return (rubX_ - x) * rubDirection_ >= minimumStroke;
}

bool PetStrokes::Up(double x, double y, std::uint64_t now) {
    if (x < 60 || x > 132 || y < 60 || y > 197) {
        rising_ = false;
        return false;
    }
    if (rising_ && (now - riseStart_ > 800 || std::abs(x - startX_) > 27 || y > highestY_ + 13)) {
        rising_ = false;
    }
    if (!rising_) {
        if (y >= 163) {
            rising_ = true;
            startX_ = x;
            startY_ = highestY_ = y;
            riseStart_ = now;
        }
        return false;
    }
    highestY_ = std::min(highestY_, y);
    return y <= 109 && startY_ - y >= 57;
}
