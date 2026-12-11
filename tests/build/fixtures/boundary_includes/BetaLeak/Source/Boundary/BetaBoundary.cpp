// The boundary: the one place that talks to Alpha.
#include "AlphaApi.hpp"
#include "BetaApi.hpp"

int Fixture::Beta::Answer() { return Fixture::Alpha::Answer(); }
