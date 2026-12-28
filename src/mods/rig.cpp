#include "mods/rig.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace mods {

namespace {

constexpr int kSide = kShoulderR - kShoulderL;

struct Affine {
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}, from, to;

    Vec3 Linear(Vec3 v) const { return {Dot(x, v), Dot(y, v), Dot(z, v)}; }
    Vec3 Point(Vec3 p) const { return Linear(p - from) + to; }
};

Vec3 Rotate(Vec3 v, Vec3 axis, float c, float s) {
    return v * c + Cross(axis, v) * s + axis * (Dot(axis, v) * (1.0f - c));
}

Affine Compose(const Affine& outer, const Affine& inner) {
    Affine r;
    const Vec3 cx = outer.Linear({inner.x.x, inner.y.x, inner.z.x});
    const Vec3 cy = outer.Linear({inner.x.y, inner.y.y, inner.z.y});
    const Vec3 cz = outer.Linear({inner.x.z, inner.y.z, inner.z.z});
    r.x = {cx.x, cy.x, cz.x};
    r.y = {cx.y, cy.y, cz.y};
    r.z = {cx.z, cy.z, cz.z};
    return r;
}

Affine Arc(Vec3 a, Vec3 b) {
    a = Normalize(a);
    b = Normalize(b);
    Affine r;
    const Vec3 axis = Cross(a, b);
    const float s = Length(axis), c = Dot(a, b);
    if (s < 1e-5f) return r;
    const Vec3 k = axis * (1.0f / s);
    const Vec3 cx = Rotate({1, 0, 0}, k, c, s), cy = Rotate({0, 1, 0}, k, c, s), cz = Rotate({0, 0, 1}, k, c, s);
    r.x = {cx.x, cy.x, cz.x};
    r.y = {cx.y, cy.y, cz.y};
    r.z = {cx.z, cy.z, cz.z};
    return r;
}

Affine Stretch(Vec3 dir, float along, float across) {
    const Vec3 d = Normalize(dir);
    const float k = along - across;
    Affine r;
    r.x = Vec3{across, 0, 0} + d * (k * d.x);
    r.y = Vec3{0, across, 0} + d * (k * d.y);
    r.z = Vec3{0, 0, across} + d * (k * d.z);
    return r;
}

std::string Simplify(const std::string& name) {
    std::string s;
    char prev = 0;
    for (const char c : name) {
        const bool upper = c >= 'A' && c <= 'Z';
        if (upper && prev >= 'a' && prev <= 'z') s += ' ';
        s += (c == '_' || c == '.' || c == '-' || c == ':' || c == '|') ? ' ' : c;
        prev = c;
    }
    return ' ' + Lower(s) + ' ';
}

bool Has(const std::string& s, std::initializer_list<const char*> words) {
    return std::any_of(words.begin(), words.end(), [&](const char* w) { return s.find(w) != std::string::npos; });
}

int Japanese(const std::string& n) {
    static constexpr struct {
        const char* name;
        Slot slot;
    } kCenter[] = {{"下半身", kHips}, {"センター", kHips}, {"上半身", kSpine}, {"上半身2", kChest}, {"上半身２", kChest},
                   {"首", kNeck}, {"頭", kHead}},
      kPaired[] = {{"肩", kShoulderL}, {"腕", kArmL}, {"ひじ", kElbowL}, {"手首", kWristL},
                   {"親指１", kThumbL1}, {"親指２", kThumbL2}, {"親指1", kThumbL1}, {"親指2", kThumbL2},
                   {"人指１", kIndexL1}, {"人指２", kIndexL2}, {"人指３", kIndexL3},
                   {"中指１", kMiddleL1}, {"中指２", kMiddleL2}, {"中指３", kMiddleL3},
                   {"薬指１", kRingL1}, {"薬指２", kRingL2}, {"薬指３", kRingL3},
                   {"小指１", kPinkyL1}, {"小指２", kPinkyL2}, {"小指３", kPinkyL3},
                   {"足", kThighL}, {"ひざ", kKneeL}, {"足首", kAnkleL}, {"つま先", kToeL},
                   {"足D", kThighL}, {"ひざD", kKneeL}, {"足首D", kAnkleL}, {"足先EX", kToeL}};
    for (const auto& e : kCenter) {
        if (n == e.name) return e.slot;
    }
    const bool left = n.starts_with("左"), right = n.starts_with("右");
    if (!left && !right) return -1;
    const std::string rest = n.substr(3);
    for (const auto& e : kPaired) {
        if (rest == e.name) return e.slot + (right ? kSide : 0);
    }
    return -1;
}

int Classify(const std::string& name) {
    if (const int j = Japanese(name); j >= 0) return j;
    std::string s = Simplify(name);
    if (Has(s, {" ik", "twist", "roll", " adj", "unused", "helper", "pole", "target", " end ", "nub", "ctrl", "control",
                "skirt", "hair", "breast", "bust", "boob", "eye", "jaw", "tongue", "teeth", "lip", " ear", "socket", "attach",
                "weapon", "mch ", "org ", "metacarpal", "carpal", " palm", "holster", "butt", "tail", "wing", "cape"})) {
        return -1;
    }
    const bool left = Has(s, {" left", " l ", "left "}), right = Has(s, {" right", " r ", "right "});
    int digit = 0;
    for (const char c : s) {
        if (c >= '1' && c <= '9') digit = c - '0';
    }
    if (left == right) {
        if (Has(s, {"pelvis", "hips", " hip ", "root hips"})) return kHips;
        if (Has(s, {"head neck lower", "neck"}) && !Has(s, {"neck upper"})) return kNeck;
        if (Has(s, {"head"})) return kHead;
        if (Has(s, {"spine lower"})) return kSpine;
        if (Has(s, {"chest", "spine upper", "torso"})) return kChest;
        if (Has(s, {"spine"}) && digit >= 2) return kChest;
        if (Has(s, {"spine", "waist", "abdomen", "stomach"})) return kSpine;
        return -1;
    }
    const int side = right ? kSide : 0;
    static constexpr struct {
        const char* word;
        int first, joints;
    } kFingers[] = {{"thumb", kThumbL1, 2}, {"index", kIndexL1, 3}, {"middle", kMiddleL1, 3}, {"mid ", kMiddleL1, 3},
                    {"ring", kRingL1, 3}, {"pinky", kPinkyL1, 3}, {"little", kPinkyL1, 3}, {"pinkie", kPinkyL1, 3}};
    for (const auto& f : kFingers) {
        if (s.find(f.word) == std::string::npos) continue;
        const int joint = Has(s, {"distal"}) ? (f.joints == 2 ? 2 : 3)
                          : Has(s, {"intermediate"}) ? 2
                          : Has(s, {"proximal"}) ? 1 : std::max(digit, 1);
        return joint <= f.joints ? f.first + joint - 1 + side : -1;
    }
    if (const size_t at = s.find("finger"); at != std::string::npos) {
        static constexpr int kFirst[] = {kThumbL1, kIndexL1, kMiddleL1, kRingL1, kPinkyL1};
        const std::string tail = s.substr(at + 6);
        const size_t d = tail.find_first_of("0123456789");
        if (d == std::string::npos) return -1;
        const char next = d + 1 < tail.size() ? tail[d + 1] : ' ';
        const bool xps = s.starts_with(" arm ");
        const int finger = tail[d] - '0' - (xps ? 1 : 0);
        const int joint = xps ? next - 'a' : (next >= '1' && next <= '9' ? next - '0' : 0);
        if (finger < 0 || finger > 4 || joint < 0 || joint >= (finger == 0 ? 2 : 3)) return -1;
        return kFirst[finger] + joint + side;
    }
    if (Has(s, {"clavicle", "collar"})) return kShoulderL + side;
    if (Has(s, {"shoulder 2"})) return kArmL + side;
    if (Has(s, {"shoulder"})) return kShoulderL + side;
    if (Has(s, {"forearm", "fore arm", "lowerarm", "lower arm", "elbow"})) return kElbowL + side;
    if (Has(s, {"upperarm", "upper arm"})) return kArmL + side;
    if (Has(s, {"hand", "wrist"})) return kWristL + side;
    if (Has(s, {"toe", " ball"})) return kToeL + side;
    if (Has(s, {"foot", "ankle"})) return kAnkleL + side;
    if (Has(s, {"thigh", "upleg", "up leg", "upperleg", "upper leg"})) return kThighL + side;
    if (Has(s, {"knee", "calf", "shin", "lowerleg", "lower leg"})) return kKneeL + side;
    if (Has(s, {" arm"})) return kArmL + side;
    if (Has(s, {" leg"})) return kKneeL + side;
    return -1;
}

int ParentSlot(int slot) {
    if (slot == kHips) return -1;
    const int side = slot >= kShoulderR ? kSide : 0;
    const int s = slot - side;
    if (s <= kHead) return s - 1;
    if (s == kShoulderL) return kChest;
    if (s == kThighL) return kHips;
    if (s == kThumbL1 || s == kIndexL1 || s == kMiddleL1 || s == kRingL1 || s == kPinkyL1) return kWristL + side;
    return slot - 1;
}

bool Required(const std::array<int, kSlotCount>& bone) {
    for (const int s : {kArmL, kElbowL, kWristL, kThighL, kKneeL, kAnkleL}) {
        if (bone[static_cast<size_t>(s)] < 0 || bone[static_cast<size_t>(s + kSide)] < 0) return false;
    }
    return bone[kHead] >= 0 || bone[kNeck] >= 0;
}

template <typename F>
void ForVertices(Model& m, F f) {
    for (Mesh& mesh : m.meshes) {
        for (Vertex& v : mesh.vertices) f(v);
    }
}

void Bounds(Model& m, Vec3& lo, Vec3& hi) {
    constexpr float kInf = std::numeric_limits<float>::infinity();
    lo = {kInf, kInf, kInf};
    hi = {-kInf, -kInf, -kInf};
    ForVertices(m, [&](const Vertex& v) {
        lo = {std::min(lo.x, v.pos.x), std::min(lo.y, v.pos.y), std::min(lo.z, v.pos.z)};
        hi = {std::max(hi.x, v.pos.x), std::max(hi.y, v.pos.y), std::max(hi.z, v.pos.z)};
    });
}

float SegmentDistance(Vec3 p, Vec3 a, Vec3 b) {
    const Vec3 d = b - a;
    const float t = std::clamp(Dot(p - a, d) / std::max(Dot(d, d), 1e-9f), 0.0f, 1.0f);
    return Length(p - (a + d * t));
}

void GuessSkeleton(Model& m, const Skeleton& target, std::array<Vec3, kSlotCount>& joint) {
    Vec3 lo, hi;
    Bounds(m, lo, hi);
    const float height = std::max(hi.y - lo.y, 1e-6f);
    const float k = height / 178.0f;
    const Vec3 base{(lo.x + hi.x) * 0.5f, lo.y, 0.0f};
    float cz = 0.0f, n = 0.0f;
    ForVertices(m, [&](const Vertex& v) {
        if (std::fabs(v.pos.x - base.x) < height * 0.1f) cz += v.pos.z, n += 1.0f;
    });
    cz = n > 0.0f ? cz / n : (lo.z + hi.z) * 0.5f;
    for (size_t s = 0; s < kSlotCount; ++s) {
        joint[s] = target.pos[s] * k + Vec3{base.x, base.y, cz};
    }
    for (const int side : {0, kSide}) {
        const float sign = side ? -1.0f : 1.0f;
        Vec3 tip{};
        float best = -1.0f;
        ForVertices(m, [&](const Vertex& v) {
            const float reach = (v.pos.x - base.x) * sign;
            if (v.pos.y > lo.y + height * 0.3f && reach > best) best = reach, tip = v.pos;
        });
        const size_t arm = static_cast<size_t>(kArmL + side);
        const Vec3 shoulder = joint[arm];
        const Vec3 old_tip = target.pos[static_cast<size_t>(kMiddleL3 + side)] * k + Vec3{base.x, base.y, cz};
        const Affine turn = Arc(old_tip - shoulder, tip - shoulder);
        const float scale = std::clamp(Length(tip - shoulder) / std::max(Length(old_tip - shoulder), 1e-6f), 0.5f, 1.3f);
        for (int s = kElbowL + side; s <= kPinkyL3 + side; ++s) {
            Vec3& j = joint[static_cast<size_t>(s)];
            j = shoulder + turn.Linear(j - shoulder) * scale;
        }
    }
    static constexpr int kEnd[] = {kSpine, kChest, kNeck, kHead, -1, kArmL, kElbowL, kWristL, kMiddleL1};
    ForVertices(m, [&](Vertex& v) {
        std::vector<std::pair<float, int>> near;
        for (int s = 0; s < kSlotCount; ++s) {
            const int half = s >= kShoulderR ? s - kSide : s;
            const int off = s - half;
            if (half > kWristL && half < kThighL) continue;
            if (half == kShoulderL) continue;
            Vec3 a = joint[static_cast<size_t>(s)], b = a;
            if (half == kHead) b = a + Vec3{0, height * 0.1f, 0};
            else if (half < kThighL) b = joint[static_cast<size_t>(kEnd[half] + (half <= kHead ? 0 : off))];
            else if (half != kToeL) b = joint[static_cast<size_t>(s + 1)];
            else b = a + Vec3{0, 0, height * 0.05f};
            near.push_back({SegmentDistance(v.pos, a, b), s});
        }
        std::partial_sort(near.begin(), near.begin() + 3, near.end());
        v.bone = {-1, -1, -1, -1};
        v.weight = {};
        const float floor = height * 0.004f;
        float sum = 0.0f;
        for (int i = 0; i < 3; ++i) {
            const float w = std::pow(near[0].first + floor, 4.0f) / std::pow(near[static_cast<size_t>(i)].first + floor, 4.0f);
            if (w < 0.05f) break;
            v.bone[static_cast<size_t>(i)] = near[static_cast<size_t>(i)].second;
            v.weight[static_cast<size_t>(i)] = w;
            sum += w;
        }
        for (float& w : v.weight) w /= sum;
    });
}

}

int SlotForHanimId(int id) {
    static constexpr struct {
        int id;
        Slot slot;
    } kIds[] = {{2, kHips}, {5, kSpine}, {8, kChest}, {11, kNeck}, {14, kHead},
                {18, kShoulderL}, {21, kArmL}, {22, kElbowL}, {25, kWristL}, {29, kThumbL1}, {30, kThumbL2},
                {48, kIndexL1}, {49, kIndexL2}, {50, kIndexL3}, {43, kMiddleL1}, {44, kMiddleL2}, {45, kMiddleL3},
                {33, kRingL1}, {34, kRingL2}, {35, kRingL3}, {38, kPinkyL1}, {39, kPinkyL2}, {40, kPinkyL3},
                {90, kThighL}, {91, kKneeL}, {94, kAnkleL}, {95, kToeL},
                {53, kShoulderR}, {56, kArmR}, {57, kElbowR}, {60, kWristR}, {64, kThumbR1}, {65, kThumbR2},
                {83, kIndexR1}, {84, kIndexR2}, {85, kIndexR3}, {78, kMiddleR1}, {79, kMiddleR2}, {80, kMiddleR3},
                {68, kRingR1}, {69, kRingR2}, {70, kRingR3}, {73, kPinkyR1}, {74, kPinkyR2}, {75, kPinkyR3},
                {98, kThighR}, {99, kKneeR}, {102, kAnkleR}, {103, kToeR}};
    for (const auto& e : kIds) {
        if (e.id == id) return e.slot;
    }
    return -1;
}

bool FitModel(Model& model, const Skeleton& target, std::string& note, std::string& err) {
    std::array<int, kSlotCount> bone;
    bone.fill(-1);
    std::vector<int> depth(model.bones.size(), 0), slot_of(model.bones.size(), -1);
    for (size_t i = 0; i < model.bones.size(); ++i) {
        for (int p = model.bones[i].parent; p >= 0 && depth[i] < 1024; p = model.bones[static_cast<size_t>(p)].parent) ++depth[i];
    }
    std::vector<float> used(model.bones.size(), 0.0f);
    ForVertices(model, [&](const Vertex& v) {
        for (size_t k = 0; k < 4; ++k) {
            if (v.weight[k] <= 0.0f) continue;
            int b = v.bone[k];
            for (int guard = 0; b >= 0 && guard < 1024; ++guard, b = model.bones[static_cast<size_t>(b)].parent) {
                used[static_cast<size_t>(b)] += v.weight[k];
            }
        }
    });
    for (size_t i = 0; i < model.bones.size(); ++i) {
        const int s = Classify(model.bones[i].name);
        if (s < 0) continue;
        slot_of[i] = s;
        int& b = bone[static_cast<size_t>(s)];
        const bool better = b < 0 || (used[i] > 0.0f && used[static_cast<size_t>(b)] <= 0.0f) ||
                            ((used[i] > 0.0f) == (used[static_cast<size_t>(b)] > 0.0f) && depth[i] < depth[static_cast<size_t>(b)]);
        if (better) b = static_cast<int>(i);
    }

    std::array<Vec3, kSlotCount> joint{};
    std::array<bool, kSlotCount> have{};
    if (Required(bone)) {
        for (size_t s = 0; s < kSlotCount; ++s) {
            have[s] = bone[s] >= 0;
            if (have[s]) joint[s] = model.bones[static_cast<size_t>(bone[s])].pos;
        }
        const std::vector<Bone>& bones = model.bones;
        ForVertices(model, [&](Vertex& v) {
            const std::array<int, 4> ids = v.bone;
            const std::array<float, 4> w = v.weight;
            v.bone = {-1, -1, -1, -1};
            v.weight = {};
            float total = 0.0f;
            for (size_t k = 0; k < 4; ++k) {
                if (w[k] <= 0.0f) continue;
                int b = ids[k];
                for (int guard = 0; b >= 0 && slot_of[static_cast<size_t>(b)] < 0 && guard < 1024; ++guard) {
                    b = bones[static_cast<size_t>(b)].parent;
                }
                AddInfluence(v, b >= 0 ? slot_of[static_cast<size_t>(b)] : int{kHips}, w[k]);
            }
            for (const float x : v.weight) total += x;
            if (total <= 0.0f) AddInfluence(v, kHips, 1.0f), total = 1.0f;
            for (float& x : v.weight) x /= total;
        });
    } else {
        GuessSkeleton(model, target, joint);
        have.fill(true);
        note = model.bones.size() > 4 ? "Bone names not recognized, rigged by shape" : "No skeleton, rigged by shape";
    }

    auto at = [&](int s) -> Vec3& { return joint[static_cast<size_t>(s)]; };
    auto goal = [&](int s) { return target.pos[static_cast<size_t>(s)]; };
    auto mid = [](Vec3 a, Vec3 b) { return (a + b) * 0.5f; };

    Vec3 hips = mid(at(kThighL), at(kThighR)), chest = mid(at(kArmL), at(kArmR));
    const Vec3 up = Normalize(chest - hips);
    Vec3 left = at(kArmL) - at(kArmR);
    left = Normalize(left - up * Dot(left, up));
    if (Length(chest - hips) < 1e-6f || Length(at(kArmL) - at(kArmR)) < 1e-6f) {
        err = "The model skeleton is not a standing humanoid";
        return false;
    }
    Affine upright;
    auto snap = [](Vec3 v) {
        const float ax = std::fabs(v.x), ay = std::fabs(v.y), az = std::fabs(v.z);
        if (ax > 0.95f) return Vec3{v.x > 0 ? 1.0f : -1.0f, 0, 0};
        if (ay > 0.95f) return Vec3{0, v.y > 0 ? 1.0f : -1.0f, 0};
        if (az > 0.95f) return Vec3{0, 0, v.z > 0 ? 1.0f : -1.0f};
        return v;
    };
    upright.x = snap(left);
    upright.y = snap(up);
    upright.z = Normalize(Cross(upright.x, upright.y));
    for (Vec3& j : joint) j = upright.Point(j);
    ForVertices(model, [&](Vertex& v) {
        v.pos = upright.Point(v.pos);
        v.normal = upright.Linear(v.normal);
    });
    hips = upright.Point(hips);
    chest = upright.Point(chest);

    Vec3 lo, hi;
    Bounds(model, lo, hi);
    const Vec3 goal_hips = mid(goal(kThighL), goal(kThighR)), goal_chest = mid(goal(kArmL), goal(kArmR));
    const float ankle = mid(at(kAnkleL), at(kAnkleR)).y, goal_ankle = mid(goal(kAnkleL), goal(kAnkleR)).y;
    const float size = (goal_chest.y - goal_ankle) / std::max(chest.y - ankle, 1e-6f);

    std::array<Affine, kSlotCount> xf;
    auto set = [&](int s, Affine a, Vec3 from, Vec3 to) {
        a.from = from;
        a.to = to;
        xf[static_cast<size_t>(s)] = a;
    };

    Affine torso = Compose(Stretch(goal_chest - goal_hips, Length(goal_chest - goal_hips) / Length(chest - hips), size),
                           Arc(chest - hips, goal_chest - goal_hips));
    const float width = std::clamp(Length(goal(kArmL) - goal(kArmR)) / (Length(at(kArmL) - at(kArmR)) * size), 0.7f, 1.4f);
    torso.x = torso.x * width;
    for (const int s : {kHips, kSpine, kChest, kShoulderL, kShoulderR}) set(s, torso, hips, goal_hips);
    const int neck = have[kNeck] ? kNeck : kHead;
    const Vec3 neck_to = xf[kChest].Point(at(neck));
    for (const int s : {kNeck, kHead}) set(s, Stretch({0, 1, 0}, size, size), at(neck), neck_to);

    for (const int side : {0, kSide}) {
        Affine turn;
        const auto limb = [&](int from, int to) {
            const Vec3 src = at(to) - at(from), dst = goal(to) - goal(from);
            turn = Compose(Arc(turn.Linear(src), dst), turn);
            const float along = Length(dst) / std::max(Length(src), 1e-6f);
            set(from, Compose(Stretch(dst, along, size), turn), at(from), goal(from));
        };
        limb(kArmL + side, kElbowL + side);
        limb(kElbowL + side, kWristL + side);
        const int wrist = kWristL + side, middle = kMiddleL1 + side;
        if (have[static_cast<size_t>(middle)] && Length(at(middle) - at(wrist)) > 1e-6f) {
            turn = Compose(Arc(turn.Linear(at(middle) - at(wrist)), goal(middle) - goal(wrist)), turn);
        }
        for (int s = wrist; s <= kPinkyL3 + side; ++s) {
            set(s, Compose(Stretch({1, 0, 0}, size, size), turn), at(wrist), goal(wrist));
        }
        turn = {};
        limb(kThighL + side, kKneeL + side);
        limb(kKneeL + side, kAnkleL + side);
        const int foot = kAnkleL + side;
        const float sole = std::max(at(foot).y - lo.y, 1e-6f);
        const float drop = std::clamp(goal(foot).y / sole, size * 0.5f, size * 1.5f);
        for (const int s : {foot, kToeL + side}) set(s, Stretch({0, 1, 0}, drop, size), at(foot), goal(foot));
    }

    ForVertices(model, [&](Vertex& v) {
        Vec3 p{}, n{};
        for (size_t k = 0; k < 4; ++k) {
            if (v.weight[k] <= 0.0f) continue;
            const Affine& a = xf[static_cast<size_t>(v.bone[k])];
            p = p + a.Point(v.pos) * v.weight[k];
            n = n + a.Linear(v.normal) * v.weight[k];
        }
        v.pos = p;
        v.normal = Normalize(n);
        for (size_t k = 0; k < 4; ++k) {
            if (v.weight[k] <= 0.0f) continue;
            int s = v.bone[k];
            while (s >= 0 && target.node[static_cast<size_t>(s)] < 0) s = ParentSlot(s);
            v.bone[k] = s >= 0 ? target.node[static_cast<size_t>(s)] : 0;
        }
    });
    return true;
}

}
