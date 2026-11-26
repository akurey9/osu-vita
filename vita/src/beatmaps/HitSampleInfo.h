#pragma once
// Ports of BankHitSampleInfo, FileHitSampleInfo and SequenceHitSampleInfo.
// Kotlin uses a class hierarchy; here one value type carries a kind tag.

#include <string>
#include <utility>
#include <vector>

#include "beatmaps/Constants.h"

namespace odv {

struct HitSampleInfo {
    enum class Kind { Bank, File };

    static constexpr const char* HIT_WHISTLE = "hitwhistle";
    static constexpr const char* HIT_FINISH = "hitfinish";
    static constexpr const char* HIT_NORMAL = "hitnormal";
    static constexpr const char* HIT_CLAP = "hitclap";

    Kind kind = Kind::Bank;
    std::string name;          // Bank: sample name (e.g. "hitnormal")
    std::string filename;      // File: custom sample filename
    SampleBank bank = SampleBank::None;
    int customSampleBank = 0;
    int volume = 0;
    bool isLayered = false;

    static HitSampleInfo makeBank(std::string name, SampleBank bank = SampleBank::None, int customSampleBank = 0,
                                  int volume = 0, bool isLayered = false) {
        HitSampleInfo s;
        s.kind = Kind::Bank;
        s.name = std::move(name);
        s.bank = bank;
        s.customSampleBank = customSampleBank;
        s.volume = volume;
        s.isLayered = isLayered;
        return s;
    }

    static HitSampleInfo makeFile(std::string filename, int volume = 0) {
        HitSampleInfo s;
        s.kind = Kind::File;
        s.filename = std::move(filename);
        s.volume = volume;
        return s;
    }

    bool isBank() const { return kind == Kind::Bank; }

    // Skin lookup order (BankHitSampleInfo.lookupNames / FileHitSampleInfo.lookupNames).
    std::vector<std::string> lookupNames() const {
        std::vector<std::string> out;
        if (kind == Kind::Bank) {
            std::string prefix = sampleBankPrefix(bank);
            if (customSampleBank >= 2) out.push_back(prefix + "-" + name + std::to_string(customSampleBank));
            out.push_back(prefix + "-" + name);
            out.push_back(name);
        } else {
            out.push_back(filename);
            std::string base = filename;
            size_t slash = base.find_last_of("/\\");
            if (slash != std::string::npos) base = base.substr(slash + 1);
            size_t dot = base.find_last_of('.');
            if (dot != std::string::npos) base = base.substr(0, dot);
            out.push_back(base);
        }
        return out;
    }

    bool useBeatmapSample() const { return kind == Kind::File || customSampleBank >= 1; }
};

struct SequenceHitSampleInfo {
    std::vector<std::pair<double, HitSampleInfo>> samples;

    bool isEmpty() const { return samples.empty(); }

    const HitSampleInfo* sampleAt(double time) const {
        if (samples.empty() || time < samples[0].first) return nullptr;
        if (time >= samples.back().first) return &samples.back().second;

        int l = 0;
        int r = static_cast<int>(samples.size()) - 2;
        while (l <= r) {
            int pivot = l + ((r - l) >> 1);
            double t = samples[pivot].first;
            if (t < time) l = pivot + 1;
            else if (t > time) r = pivot - 1;
            else return &samples[pivot].second;
        }
        return &samples[l - 1].second;
    }
};

} // namespace odv
