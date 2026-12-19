# Converter GUI Packaging

`scripts/package_converter_gui.ps1` creates a portable Windows folder and ZIP
for local OPX Converter GUI testing. It does not build OPX itself; run it after
a Release build.

Example E57-enabled build:

```powershell
$env:PATH = "C:\path\to\vcpkg\installed\x64-mingw-dynamic\bin;C:\path\to\mingw64\bin;$env:PATH"
cmake -S . -B build-gui-release -DCMAKE_BUILD_TYPE=Release -DOPX_ENABLE_E57=ON
cmake --build build-gui-release --config Release
powershell -ExecutionPolicy Bypass -File scripts/package_converter_gui.ps1 -BuildDir build-gui-release -SmokeTest
```

Example combined E57 and LAZ build:

```powershell
$env:PATH = "C:\path\to\vcpkg\installed\x64-mingw-dynamic\bin;C:\path\to\laszip\bin;C:\path\to\mingw64\bin;$env:PATH"
cmake -S . -B build-gui-release `
  -DCMAKE_BUILD_TYPE=Release `
  -DOPX_ENABLE_E57=ON `
  -DOPX_ENABLE_LAZ=ON `
  -DCMAKE_PREFIX_PATH="C:\path\to\vcpkg\installed\x64-mingw-dynamic;C:\path\to\laszip"
cmake --build build-gui-release --config Release
powershell -ExecutionPolicy Bypass -File scripts/package_converter_gui.ps1 `
  -BuildDir build-gui-release `
  -SmokeTest `
  -E57SmokeFile "C:\path\sample.e57" `
  -LazSmokeFile "C:\path\sample.laz"
```

Use `-DCMAKE_BUILD_TYPE=Release` for portable packages with MinGW and vcpkg.
If the build type is left unset, CMake package imports can select debug backend
DLLs such as `libE57Format-d.dll`; those are usually not present in a normal
release package folder. The generated `PACKAGE_MANIFEST.json` and
`README_CONVERTER_GUI_ALPHA.txt` record the build type that was packaged.

The script packages:

- `opx-converter-gui.exe`
- `opx-converter.exe`
- `opx-import-pointcloud.exe`
- `opx-validate.exe`
- `opx-info.exe`
- optional diagnostics tools when present in the build:
  - `opx-check-layout.exe`
  - `opx-benchmark.exe`
- MinGW runtime DLLs such as `libstdc++-6.dll`, `libgcc_s_seh-1.dll`, and
  `libwinpthread-1.dll`
- optional backend/runtime DLLs found in the build directory or `PATH`,
  including `libE57Format.dll`, `libxerces-c.dll`, LASzip, and `libzstd.dll`
- converter/import documentation
- `README_CONVERTER_GUI_ALPHA.txt`
- `PACKAGE_MANIFEST.json`, a path-neutral manifest with included tools,
  runtime DLLs, backend option state, and smoke-test status

Output defaults:

```text
build/OPX-Converter-GUI-Alpha-E57/
build/OPX-Converter-GUI-Alpha-E57-win64.zip
```

Backend note: DLLs alone do not enable optional backends. The build must be
configured with `-DOPX_ENABLE_E57=ON`, `-DOPX_ENABLE_LAZ=ON`, or
`-DOPX_ENABLE_ZSTD=ON` before packaging. The packaging README records both the
CMake option state and the detected DLL state so a package can be checked before
it is copied to another machine. A `libzstd.dll` can appear as a runtime
dependency of another backend even when the OPX ZSTD PointTile codec is
disabled; check the `OPX ZSTD PointTile codec` line for the actual stream-codec
status.
The GUI also blocks E57 or LAZ conversion immediately when the selected input
requires a backend that is not built into the package, instead of starting a
long-running job that later fails with a generic backend error.

Smoke test the package from the packaging script:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/package_converter_gui.ps1 -BuildDir build-gui-release -SmokeTest
```

`-SmokeTest` runs the portable EXEs from the package folder, verifies `--help`
for the GUI/CLI tools, converts a tiny CSV through `opx-converter.exe`, then
validates and inspects the generated OPX. This catches missing MinGW runtime
DLLs and stale converter binaries before the ZIP is handed to a user.
The same run records `smoke_test.status = "passed"` in
`PACKAGE_MANIFEST.json`, which is safer to inspect than scraping console logs.

Optional backend smoke tests can be added without converting a full large
dataset:

```powershell
powershell -ExecutionPolicy Bypass -File scripts/package_converter_gui.ps1 `
  -BuildDir build-gui-release `
  -SmokeTest `
  -E57SmokeFile "C:\path\sample.e57"
```

The E57/LAZ smoke path runs `opx-converter --inspect` from the portable folder
and checks that the report detects the expected format and exposes non-empty
point or scan diagnostics. This is intentionally lighter than a full
conversion, but it verifies that the optional backend is both built and
loadable through the packaged DLLs.

Manual smoke test the package from the portable folder:

```powershell
.\opx-converter-gui.exe
.\opx-converter.exe --help
.\opx-validate.exe --help
.\opx-info.exe --help
```

For large E57 regression testing:

```powershell
.\opx-converter.exe "C:\path\scan.e57" "C:\path\scan.opx" --preset viewer --chunk-size 250000 --validate --summary --report "C:\path\scan.json"
.\opx-validate.exe "C:\path\scan.opx"
.\opx-info.exe --summary "C:\path\scan.opx"
.\opx-check-layout.exe "C:\path\scan.opx" --profile viewer
.\opx-benchmark.exe "C:\path\scan.opx" --stream-tiles 32 --viewer-point-budget 500000 --viewer-tile-budget 64
```

The GUI summary mirrors the CLI report for viewer-facing diagnostics. In
particular, it shows the initial overview point and tile budget, the selected
overview source points, the estimated first-paint point count, and the overview
stride. For very large scans this explains why the Viewer may initially show a
budgeted overview instead of every converted point; it is a loading policy, not
evidence that the Converter skipped source data.
