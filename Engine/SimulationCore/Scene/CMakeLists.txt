# Runic::Scene (Simulation core): .runicscene and .runicprefab files, the section registry, instantiation into an ECS
# world and capture back, stable IDs. SCENE-1 (slice 9) starts it. Contract: ARCHITECTURE.md.
runic_add_module(Scene
    GROUP SimulationCore
    PUBLIC_DEPS Runic::Core Runic::Content Runic::ECS
    HEADLESS)
