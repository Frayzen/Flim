#pragma once

#include <cassert>
#include <cstdint>

namespace fvm {

// Spatial dimension of a mesh (1, 2 or 3).
class Dimension {
private:
  uint8_t val;

public:
  constexpr Dimension(int v) : val(static_cast<uint8_t>(v)) {
    assert(v >= 1 && v <= 3 && "Dimension must be 1, 2 or 3");
  }

  constexpr operator uint8_t() const { return val; }

  static const Dimension one;
  static const Dimension two;
  static const Dimension three;
};

inline constexpr Dimension Dimension::one = Dimension(1);
inline constexpr Dimension Dimension::two = Dimension(2);
inline constexpr Dimension Dimension::three = Dimension(3);

} // namespace fvm
