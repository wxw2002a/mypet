#pragma once

#include <cstdint>

enum class Stroke { None, Rub, Up };

class PetStrokes {
public:
    Stroke Move(double x, double y, std::uint64_t now);
    void Reset();

private:
    bool Rub(double x, double y, std::uint64_t now);
    bool Up(double x, double y, std::uint64_t now);

    bool inBelly_ = false;
    double rubX_ = 0;
    std::uint64_t lastRubTime_ = 0;
    int rubDirection_ = 0;
    double strokeDistance_ = 0;
    bool completedStroke_ = false;

    bool rising_ = false;
    double startX_ = 0;
    double startY_ = 0;
    double highestY_ = 0;
    std::uint64_t riseStart_ = 0;
};
