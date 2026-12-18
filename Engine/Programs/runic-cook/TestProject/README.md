# runic-cook/TestProject

The project the CTest `programs.runic_cook` cooks (COOK-1 and IMP-1, slice 12): `World/test_region.runicscene` places
the Importer's test region twice, 8,600 km out, once mirrored (`scale: [-1, 1, 1]`). The test copies this folder into
the build tree and the glTF from `Engine/Tools/Importer/Tests/Data/test_region.glb` into its `Content/TestRegion/`, so
the source tree holds no imported or cooked files. RunicClient `--cooked` and RunicServer `--cooked` load what it
cooks.
