#pragma once
// JVM number <-> text conversions that matter for byte-compatible output:
//  - Float.toString (used by kotlinx JSON for mod settings and by
//    StatisticV2.compile for the accuracy field),
//  - Kotlin Float.preciseRoundBy (BigDecimal(Float.toString()).setScale(HALF_UP)),
//  - Kotlin String.toFloatOrNull / toIntOrNull.

#include <cstdint>
#include <optional>
#include <string>

namespace odv::jvm {

// Shortest decimal that rounds back to `f` (finite, non-zero): value =
// 0.d1d2...dn * 10^(exponent + 1), i.e. d1 is the digit with weight 10^exponent.
struct Decimal {
    bool negative = false;
    std::string digits;  // no leading/trailing zeros, at least one digit
    int exponent = 0;
};
Decimal shortestDecimal(float f);

// java.lang.Float.toString: "1.0", "0.75", "1.0E7", "1.0E-4", "NaN", "Infinity".
// Uses the shortest round-tripping digits (the JDK 19+ specification; older
// JDKs agree for every value that occurs in mod settings and accuracies).
std::string floatToString(float f);

// java.lang.Double.toString (same layout rules as floatToString, up to 17 digits).
std::string doubleToString(double d);

// com.osudroid.math.preciseRoundBy(Float).
float preciseRoundBy(float v, int precision);

// Kotlin String.toFloatOrNull (Java Float.parseFloat grammar, decimal only).
std::optional<float> toFloatOrNull(const std::string& s);
// Kotlin String.toIntOrNull.
std::optional<int32_t> toIntOrNull(const std::string& s);
// Kotlin String.toLongOrNull.
std::optional<int64_t> toLongOrNull(const std::string& s);

} // namespace odv::jvm
