// Derived code reaching past the boundary.
#include "BetaApi.hpp"
#include <AlphaApi.hpp>

int Fixture::Beta::Twice() { return 2 * Fixture::Alpha::Answer(); }
