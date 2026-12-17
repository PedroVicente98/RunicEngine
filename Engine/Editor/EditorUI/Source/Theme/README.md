# EditorUI/Source/Theme

`EditorTheme.cpp`: the color tokens and the ImGui colors each sets, `DarkTheme` and `LightTheme` (ImGui's styles as
tokens), the theme file read with yyjson, and `Detail::ApplyTheme`, the one place the theme becomes ImGui's style.
`ThemeStyle.hpp` declares it for the shell. Filled by EDT-1.
