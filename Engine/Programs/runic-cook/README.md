# runic-cook

Headless cooking (RunicDocs › Repositories, build targets and processes › Processes; Tools (Engine) › Cooker): what
build machines run, and what the RunicEditor's cook does inside the editor. Never shipped.

- **Status:** COOK-1 and IMP-1 (slice 12). `runic-cook --project <folder> [--namespace engine|game]` imports every
  source under the project's `Content/` into `Build/Cache` (Runic::Importer: a `.runicmeta` beside each source, an
  unchanged source skipped), reads every `World/*.runicscene` with `Cooker::ReadCookScene` (its `engine:render_mesh`
  placements and the assets they name from the import cache; the scene's content name from its path,
  `<namespace>:world/<name>`) and cooks them all into `Build/Cooked` with `Cooker::Cook`. Problems and warnings go to
  the standard error, one per line. Exit code 0 when everything imported and cooked, 1 when anything failed (a failed
  cook leaves the previous one as it was), 2 for a wrong command line. The namespace defaults to `game`: a game's
  project; the Engine's test projects pass `engine`.
- A plain `main`, not the Engine's entry point: a cook runs once and exits, with no frame loop and no layers.
- **Test project:** [`TestProject/`](TestProject/README.md), the Importer's test region placed twice, once mirrored.
- **CTest:** `programs.runic_cook` (`CookTestProject.cmake`): the test project copied into the build tree with the
  Importer's test glTF, cooked twice (the second run finds the source unchanged). It sets up the fixture
  `runic_cooked_test_project` that `programs.runic_client_cooked`, `programs.runic_client_cooked_mirrored` and
  `programs.runic_server_cooked` read.

A program is a composition root, not a module: no catalog row and no `Public/`. It joins the build with the tools
(`RUNIC_ENGINE_BUILD_TOOLS`).
