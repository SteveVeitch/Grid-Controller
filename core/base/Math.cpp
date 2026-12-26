#include "base/Math.h"

// Explicit instantiations keep the MathConstants definitions available to any
// consumer that takes their address.
namespace gc
{
template struct MathConstants<float>;
template struct MathConstants<double>;
} // namespace gc
