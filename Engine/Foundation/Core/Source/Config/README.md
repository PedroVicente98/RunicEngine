# Runic::Core › Source/Config

Process configuration: typed settings read once at start from defaults, the module's JSON settings file (checked against its schema, the declared settings) and the command line (`--key=value`), in that order of precedence (worker count, ports, paths, development flags); no environment variables; an unknown key or a bad value is reported with its source.

- **Filled by:** CORE-8 (slice 6 on the preview branch; reworked in Phase A's slice 6)
- **Status:** CORE-8 has `ProcessConfig.cpp` (the declared settings, the settings files and the command line, and their problem reports behind `Public/ProcessConfig.hpp`) and `SettingsJson.hpp/.cpp` (`Runic::Core::Detail`: a JSON text as plain values; the one file that includes yyjson)

Private to `Runic::Core`: other modules reach this code only through the module's public headers. Files here use namespace `Runic::Core` (or `Runic::Core::Detail` for helpers several files of the module share); a helper used by one file sits in an unnamed namespace inside that file. Layout and rules: [the module's README](../../README.md).
