# Engine module catalog: one row per module of RunicDocs › Architecture › Repositories, build targets and processes
# › Engine modules (the architecture source of truth; there is no copy of it in this repository). Slice 0 (BUILD-1,
# BUILD-2, MATH-1) moved it to the standalone layout: no Godot, Runic::Math below Core, Runic::Spatial renamed
# Runic::Spatial, and the Renderer, Window, Text, UI, Camera, DevOverlay, Importer, PCG, editor and plugin rows.
# The "Depends on" column is a ceiling (ALLOWS); third parties are PRIVATE unless listed in PUBLIC_EXCEPTIONS.
# Third parties are library IDs that cmake/Dependencies.cmake maps to targets; a package that first links a library
# adds it to its row. Changing a module or a dependency is an owner decision recorded in RunicDocs first;
# checks.catalog_sync keeps this file equal to that table (read from the RunicDocs checkout, RUNIC_DOCS_DIR).


# ---- Foundation ----
# GLM types under Runic names are Math's approved public exception (RunicDocs › Module contract).
runic_catalog_module(Math
    GROUP Foundation
    THIRD_PARTY glm
    PUBLIC_EXCEPTIONS glm
    HEADLESS yes)
runic_catalog_module(Core
    GROUP Foundation
    ALLOWS Runic::Math
    THIRD_PARTY yyjson tracy mbedtls
    HEADLESS yes)
runic_catalog_module(Application
    GROUP Foundation
    ALLOWS Runic::Core
    HEADLESS yes)
runic_catalog_module(Events
    GROUP Foundation
    ALLOWS Runic::Core
    HEADLESS yes)
runic_catalog_module(Content
    GROUP Foundation
    ALLOWS Runic::Core
    HEADLESS yes)
runic_catalog_module(Assets
    GROUP Foundation
    ALLOWS Runic::Core Runic::Content
    THIRD_PARTY zstd
    HEADLESS yes)

# ---- Simulation core ----
# Flecs stays private to ECS: modules use Runic types, and the Flecs world is reachable only through
# the opt-in Runic::ECSNative target (discouraged; the dependency check lists its users).
runic_catalog_module(ECS
    GROUP SimulationCore
    ALLOWS Runic::Core
    THIRD_PARTY flecs
    HEADLESS yes)
# The former Runic::Spatial, renamed in slice 0 (RunicDocs › Concurrency and names).
runic_catalog_module(Spatial
    GROUP SimulationCore
    ALLOWS Runic::Core Runic::ECS
    HEADLESS yes)
runic_catalog_module(Physics
    GROUP SimulationCore
    ALLOWS Runic::Core Runic::Spatial
    THIRD_PARTY jolt
    HEADLESS yes)
runic_catalog_module(Simulation
    GROUP SimulationCore
    ALLOWS Runic::Core Runic::Application Runic::ECS Runic::Events Runic::Spatial Runic::Physics Runic::Content
    HEADLESS yes)
runic_catalog_module(Streaming
    GROUP SimulationCore
    ALLOWS Runic::Core Runic::Assets Runic::Spatial Runic::Physics Runic::Simulation
    HEADLESS yes)
runic_catalog_module(Scene
    GROUP SimulationCore
    ALLOWS Runic::Core Runic::Content Runic::ECS
    HEADLESS yes)

# ---- GameplayAPI ----
runic_catalog_module(Gameplay
    GROUP GameplayAPI
    ALLOWS Runic::Simulation Runic::Environment Runic::Streaming
    HEADLESS yes)
runic_catalog_module(Combat
    GROUP GameplayAPI
    ALLOWS Runic::Gameplay Runic::Physics Runic::Environment Runic::DistributedSimulation
    HEADLESS yes)
runic_catalog_module(GameplayFlow
    GROUP GameplayAPI
    ALLOWS Runic::Gameplay Runic::DistributedSimulation
    HEADLESS yes)
runic_catalog_module(Quest
    GROUP GameplayAPI
    ALLOWS Runic::GameplayFlow Runic::DistributedSimulation
    HEADLESS yes)

# ---- Scripting ----
runic_catalog_module(Scripting
    GROUP Scripting
    ALLOWS Runic::Gameplay Runic::GameplayFlow Runic::Quest Runic::Simulation Runic::Content
    THIRD_PARTY lua
    HEADLESS yes)

# ---- World systems ----
runic_catalog_module(Perception
    GROUP WorldSystems
    ALLOWS Runic::Gameplay Runic::Spatial Runic::Environment Runic::Water
    HEADLESS yes)
runic_catalog_module(Navigation
    GROUP WorldSystems
    ALLOWS Runic::Spatial Runic::Simulation Runic::Assets Runic::Streaming
    THIRD_PARTY detour
    HEADLESS yes)
runic_catalog_module(AI
    GROUP WorldSystems
    ALLOWS Runic::Gameplay Runic::Combat Runic::Perception Runic::Navigation
    THIRD_PARTY behaviortree
    PUBLIC_EXCEPTIONS behaviortree-nodes
    HEADLESS yes)
runic_catalog_module(Environment
    GROUP WorldSystems
    ALLOWS Runic::Core Runic::Spatial Runic::Simulation
    HEADLESS yes)
runic_catalog_module(Water
    GROUP WorldSystems
    ALLOWS Runic::Spatial Runic::Physics Runic::Simulation Runic::Gameplay Runic::Environment Runic::DistributedSimulation Runic::Streaming
    HEADLESS yes)

# ---- Networking ----
runic_catalog_module(Network
    GROUP Networking
    ALLOWS Runic::Application Runic::Simulation Runic::DistributedSimulation Runic::Gameplay Runic::Perception
    HEADLESS yes)
runic_catalog_module(Online
    GROUP Networking
    ALLOWS Runic::Core Runic::Network Runic::Simulation
    HEADLESS yes)
runic_catalog_module(DistributedSimulation
    GROUP Networking
    ALLOWS Runic::Simulation Runic::Events Runic::Spatial
    HEADLESS yes)

# ---- Presentation (never reached by a headless target) ----
runic_catalog_module(Window
    GROUP Presentation
    ALLOWS Runic::Application
    THIRD_PARTY sdl3
    HEADLESS no)
runic_catalog_module(Renderer
    GROUP Presentation
    ALLOWS Runic::Core Runic::Math Runic::Window Runic::Assets
    THIRD_PARTY vulkan_headers volk vma glslang spirv_reflect font8x8 zstd smolv respv vulkan_utility bcdec
        etcpak_decode astcenc embree
    HEADLESS no)
runic_catalog_module(Text
    GROUP Presentation
    ALLOWS Runic::Core Runic::Assets
    HEADLESS no)
runic_catalog_module(UI
    GROUP Presentation
    ALLOWS Runic::Renderer Runic::Text Runic::Client
    HEADLESS no)
runic_catalog_module(Client
    GROUP Presentation
    ALLOWS Runic::Application Runic::Simulation Runic::Network Runic::Perception Runic::Environment Runic::Water Runic::Animation Runic::Audio Runic::Assets Runic::Streaming Runic::Window
    HEADLESS no)
runic_catalog_module(Camera
    GROUP Presentation
    ALLOWS Runic::Client Runic::Physics
    HEADLESS no)
runic_catalog_module(Animation
    GROUP Presentation
    ALLOWS Runic::Core Runic::Assets Runic::ECS Runic::Simulation
    HEADLESS no)
runic_catalog_module(Audio
    GROUP Presentation
    ALLOWS Runic::Core Runic::Assets
    HEADLESS no)
runic_catalog_module(DevOverlay
    GROUP Presentation
    ALLOWS Runic::Application Runic::Window Runic::Renderer
    THIRD_PARTY imgui
    DEVELOPMENT
    HEADLESS no)

# ---- Tools ----
runic_catalog_module(Importer
    GROUP Tools
    ALLOWS Runic::Core Runic::Content Runic::Assets
    THIRD_PARTY fastgltf meshoptimizer libpng libjpeg_turbo etcpak cvtt astcenc yyjson
    HEADLESS tool)
runic_catalog_module(Cooker
    GROUP Tools
    ALLOWS Runic::Core Runic::Content Runic::Assets Runic::Spatial Runic::Physics Runic::Navigation Runic::Water Runic::Scripting Runic::Scene Runic::Importer
    THIRD_PARTY jolt recast meshoptimizer zstd
    HEADLESS tool)
runic_catalog_module(PCG
    GROUP Tools
    ALLOWS Runic::Cooker Runic::Scene
    HEADLESS tool)

# ---- Editor (never shipped) ----
runic_catalog_module(EditorUI
    GROUP Editor
    ALLOWS_ANY_MODULE
    THIRD_PARTY imgui imgui_sdl3 sdl3 yyjson lucide inter jetbrains_mono
    HEADLESS never-shipped)
runic_catalog_module(ProjectManager
    GROUP Editor
    ALLOWS_ANY_MODULE
    THIRD_PARTY yyjson imgui
    HEADLESS never-shipped)
runic_catalog_module(Viewport
    GROUP Editor
    ALLOWS_ANY_MODULE
    HEADLESS never-shipped)
runic_catalog_module(Inspector
    GROUP Editor
    ALLOWS_ANY_MODULE
    THIRD_PARTY imgui
    HEADLESS never-shipped)
runic_catalog_module(AssetBrowser
    GROUP Editor
    ALLOWS_ANY_MODULE
    HEADLESS never-shipped)
runic_catalog_module(Play
    GROUP Editor
    ALLOWS_ANY_MODULE
    HEADLESS never-shipped)
runic_catalog_module(WorldTools
    GROUP Editor
    ALLOWS_ANY_MODULE
    HEADLESS never-shipped)
runic_catalog_module(DataTools
    GROUP Editor
    ALLOWS_ANY_MODULE
    HEADLESS never-shipped)
runic_catalog_module(AITools
    GROUP Editor
    ALLOWS_ANY_MODULE
    HEADLESS never-shipped)
runic_catalog_module(AnimationTools
    GROUP Editor
    ALLOWS_ANY_MODULE
    HEADLESS never-shipped)
runic_catalog_module(AttachDocks
    GROUP Editor
    ALLOWS_ANY_MODULE
    HEADLESS never-shipped)

# ---- Plugins ----
# The RunicPlatform plugin (Engine/Plugins/RunicPlatform/): the online backend over the Platform's C++ client SDK,
# pinned like a third party when PPLG-1 first links it.
runic_catalog_module(RunicPlatform
    GROUP Plugins
    ALLOWS Runic::Online Runic::Application Runic::Simulation Runic::Core
    HEADLESS yes)

# Header-only interface targets a plugin implements; each may link Runic::Core only.
runic_catalog_interface(NetworkTransport FROM Network)
runic_catalog_interface(SimulationPort FROM Simulation)
