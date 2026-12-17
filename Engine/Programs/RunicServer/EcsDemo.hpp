#pragma once

#include "SimulationRuntime.hpp"

// RunicServer --ecs-demo (Phase A's slice 7, ECS and world coordinates): at start, in the runtime's own world, it
// creates entities at 64-bit positions far from the origin and queries them with their 3D cell keys (and shows that a
// world the registry does not know is rejected), emits one fact that two consumers read with the same ID, sets, reads
// and clears a state of each category through the state API, and times hot and content flags on 2,000 entities. It
// logs every step; nothing of it runs in a tick.

namespace Runic::Programs {

void RunEcsDemo(Simulation::SimulationRuntime &runtime);

} // namespace Runic::Programs
