#pragma once

#include <string>
#include <vector>

#include "mods/model.h"

namespace mods {

enum Slot : int {
    kHips, kSpine, kChest, kNeck, kHead,
    kShoulderL, kArmL, kElbowL, kWristL,
    kThumbL1, kThumbL2,
    kIndexL1, kIndexL2, kIndexL3, kMiddleL1, kMiddleL2, kMiddleL3,
    kRingL1, kRingL2, kRingL3, kPinkyL1, kPinkyL2, kPinkyL3,
    kThighL, kKneeL, kAnkleL, kToeL,
    kShoulderR, kArmR, kElbowR, kWristR,
    kThumbR1, kThumbR2,
    kIndexR1, kIndexR2, kIndexR3, kMiddleR1, kMiddleR2, kMiddleR3,
    kRingR1, kRingR2, kRingR3, kPinkyR1, kPinkyR2, kPinkyR3,
    kThighR, kKneeR, kAnkleR, kToeR,
    kSlotCount
};

struct Skeleton {
    std::array<int, kSlotCount> node{};
    std::array<Vec3, kSlotCount> pos{};
};

int SlotForHanimId(int id);
bool FitModel(Model& model, const Skeleton& target, std::string& note, std::string& err);

}
