param(
    [string]$BuildDir = "build-gui-release",
    [string]$OutputDir = "build/OPX-Converter-GUI-Alpha-E57",
    [string]$ZipPath = "build/OPX-Converter-GUI-Alpha-E57-win64.zip",
    [string]$Configuration = "Release",
    [switch]$SmokeTest,
    [string]$E57SmokeFile = "",
    [string]$LazSmokeFile = "",
    [switch]$Help
)

if ($Help) {
    Write-Host "Usage: powershell -ExecutionPolicy Bypass -File scripts/package_converter_gui.ps1 [options]"
    Write-Host "Options:"
    Write-Host "  -BuildDir build-gui-release"
    Write-Host "  -OutputDir build/OPX-Converter-GUI-Alpha-E57"
    Write-Host "  -ZipPath build/OPX-Converter-GUI-Alpha-E57-win64.zip"
    Write-Host "  -Configuration Release"
    Write-Host "  -SmokeTest"
    Write-Host "  -E57SmokeFile C:/path/to/sample.e57"
    Write-Host "  -LazSmokeFile C:/path/to/sample.laz"
    exit 0
}

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$BuildRoot = Join-Path $RepoRoot $BuildDir
$PackageRoot = Join-Path $RepoRoot $OutputDir
$PackageDocs = Join-Path $PackageRoot "docs"
$PackageZip = Join-Path $RepoRoot $ZipPath
$CMakeCache = Join-Path $BuildRoot "CMakeCache.txt"

function Find-Exe {
    param([string]$Name)

    $candidatePaths = @(
        (Join-Path $BuildRoot "$Name.exe"),
        (Join-Path $BuildRoot "$Configuration/$Name.exe"),
        (Join-Path $BuildRoot "tools/$Name/$Name.exe"),
        (Join-Path $BuildRoot "tools/$Name/$Configuration/$Name.exe")
    )
    foreach ($candidate in $candidatePaths) {
        if (Test-Path $candidate) {
            return (Resolve-Path $candidate).Path
        }
    }

    $found = Get-ChildItem -Path $BuildRoot -Filter "$Name.exe" -Recurse -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($null -eq $found) {
        throw "Required executable was not found in ${BuildRoot}: $Name.exe"
    }
    return $found.FullName
}

function Copy-IfExists {
    param(
        [string]$Path,
        [string]$Destination
    )
    if (Test-Path $Path) {
        Copy-Item -LiteralPath $Path -Destination $Destination -Force
        return $true
    }
    return $false
}

function Search-PathForFile {
    param([string]$Name)

    $searchDirs = New-Object System.Collections.Generic.List[string]
    if (Test-Path $BuildRoot) {
        $searchDirs.Add($BuildRoot)
    }
    $cmakePrefixPath = Get-CMakeCacheValue "CMAKE_PREFIX_PATH"
    if (-not [string]::IsNullOrWhiteSpace($cmakePrefixPath)) {
        foreach ($prefix in ($cmakePrefixPath -split ';')) {
            if ([string]::IsNullOrWhiteSpace($prefix)) {
                continue
            }
            if (Test-Path $prefix) {
                $searchDirs.Add((Resolve-Path $prefix).Path)
                $prefixBin = Join-Path $prefix "bin"
                if (Test-Path $prefixBin) {
                    $searchDirs.Add((Resolve-Path $prefixBin).Path)
                }
            }
        }
    }
    foreach ($pathPart in ($env:PATH -split ';')) {
        if (-not [string]::IsNullOrWhiteSpace($pathPart) -and (Test-Path $pathPart)) {
            $searchDirs.Add($pathPart)
        }
    }

    foreach ($dir in $searchDirs) {
        $direct = Join-Path $dir $Name
        if (Test-Path $direct) {
            return (Resolve-Path $direct).Path
        }
    }

    if (Test-Path $BuildRoot) {
        $found = Get-ChildItem -Path $BuildRoot -Filter $Name -Recurse -ErrorAction SilentlyContinue |
            Select-Object -First 1
        if ($null -ne $found) {
            return $found.FullName
        }
    }

    return $null
}

function Copy-DllIfFound {
    param([string]$Name)
    $path = Search-PathForFile $Name
    if ($null -ne $path) {
        Copy-Item -LiteralPath $path -Destination $PackageRoot -Force
        return $true
    }
    return $false
}

function Get-CMakeCacheBool {
    param([string]$Name)

    if (-not (Test-Path $CMakeCache)) {
        return $null
    }
    $line = Get-Content -LiteralPath $CMakeCache |
        Where-Object { $_ -match "^$([regex]::Escape($Name)):" } |
        Select-Object -First 1
    if ($null -eq $line) {
        return $null
    }
    return ($line -match "=(ON|TRUE|1)$")
}

function Get-CMakeCacheValue {
    param([string]$Name)

    if (-not (Test-Path $CMakeCache)) {
        return $null
    }
    $line = Get-Content -LiteralPath $CMakeCache |
        Where-Object { $_ -match "^$([regex]::Escape($Name)):" } |
        Select-Object -First 1
    if ($null -eq $line) {
        return $null
    }
    $equalsIndex = $line.IndexOf("=")
    if ($equalsIndex -lt 0 -or $equalsIndex -ge ($line.Length - 1)) {
        return ""
    }
    return $line.Substring($equalsIndex + 1)
}

if (-not (Test-Path $BuildRoot)) {
    throw "Build directory does not exist: $BuildRoot"
}

if (Test-Path $PackageRoot) {
    Remove-Item -LiteralPath $PackageRoot -Recurse -Force
}
New-Item -ItemType Directory -Force -Path $PackageRoot | Out-Null
New-Item -ItemType Directory -Force -Path $PackageDocs | Out-Null

$tools = @(
    "opx-converter-gui",
    "opx-converter",
    "opx-validate",
    "opx-info",
    "opx-import-pointcloud"
)

$optionalTools = @(
    "opx-check-layout",
    "opx-benchmark"
)

foreach ($tool in $tools) {
    $exe = Find-Exe $tool
    Copy-Item -LiteralPath $exe -Destination $PackageRoot -Force
}

$copiedOptionalTools = New-Object System.Collections.Generic.List[string]
$missingOptionalTools = New-Object System.Collections.Generic.List[string]
foreach ($tool in $optionalTools) {
    try {
        $exe = Find-Exe $tool
        Copy-Item -LiteralPath $exe -Destination $PackageRoot -Force
        $copiedOptionalTools.Add("$tool.exe")
    } catch {
        $missingOptionalTools.Add("$tool.exe")
    }
}

$docFiles = @(
    "docs/converter.md",
    "docs/pointcloud_import.md",
    "docs/e57_import.md",
    "docs/laz_interop.md",
    "docs/large_dataset_workflow.md"
)
$copiedDocs = New-Object System.Collections.Generic.List[string]
foreach ($doc in $docFiles) {
    $source = Join-Path $RepoRoot $doc
    if (Test-Path $source) {
        Copy-Item -LiteralPath $source -Destination $PackageDocs -Force
        $copiedDocs.Add($doc)
    }
}

$dllNames = @(
    "libstdc++-6.dll",
    "libgcc_s_seh-1.dll",
    "libwinpthread-1.dll",
    "libgomp-1.dll",
    "libssp-0.dll",
    "libE57Format.dll",
    "E57Format.dll",
    "libxerces-c.dll",
    "xerces-c_3_2.dll",
    "xerces-c_4_0.dll",
    "laszip.dll",
    "liblaszip.dll",
    "laszip3.dll",
    "liblaszip3.dll",
    "laszip_api3.dll",
    "liblaszip_api3.dll",
    "zstd.dll",
    "libzstd.dll"
)

$copiedDlls = New-Object System.Collections.Generic.List[string]
foreach ($dll in $dllNames) {
    if (Copy-DllIfFound $dll) {
        $copiedDlls.Add($dll)
    }
}

$buildDlls = Get-ChildItem -Path $BuildRoot -Filter "*.dll" -Recurse -ErrorAction SilentlyContinue
foreach ($dll in $buildDlls) {
    Copy-Item -LiteralPath $dll.FullName -Destination $PackageRoot -Force
    if (-not $copiedDlls.Contains($dll.Name)) {
        $copiedDlls.Add($dll.Name)
    }
}

$hasE57 = (
    ($copiedDlls.Contains("libE57Format.dll") -or
        $copiedDlls.Contains("E57Format.dll")) -and
    ($copiedDlls.Contains("libxerces-c.dll") -or
        $copiedDlls.Contains("xerces-c_3_2.dll") -or
        $copiedDlls.Contains("xerces-c_4_0.dll"))
)
$hasLaz = (
    $copiedDlls.Contains("laszip.dll") -or
    $copiedDlls.Contains("liblaszip.dll") -or
    $copiedDlls.Contains("laszip3.dll") -or
    $copiedDlls.Contains("liblaszip3.dll") -or
    $copiedDlls.Contains("laszip_api3.dll") -or
    $copiedDlls.Contains("liblaszip_api3.dll")
)
$hasZstd = $copiedDlls.Contains("zstd.dll") -or $copiedDlls.Contains("libzstd.dll")
$configuredE57 = Get-CMakeCacheBool "OPX_ENABLE_E57"
$configuredLaz = Get-CMakeCacheBool "OPX_ENABLE_LAZ"
$configuredZstd = Get-CMakeCacheBool "OPX_ENABLE_ZSTD"
$configuredBuildType = Get-CMakeCacheValue "CMAKE_BUILD_TYPE"

function Format-ConfiguredStatus {
    param($Value)
    if ($null -eq $Value) {
        return "unknown"
    }
    if ($Value) {
        return "ON"
    }
    return "OFF"
}

function Format-BuildType {
    param($Value)
    if ([string]::IsNullOrWhiteSpace($Value)) {
        return "not set"
    }
    return $Value
}

function Invoke-PackageCommand {
    param(
        [string]$Exe,
        [string[]]$Arguments
    )

    Write-Host "Smoke: $Exe $($Arguments -join ' ')"
    $previousPath = $env:PATH
    try {
        # Keep the package smoke environment narrow so missing runtime/backend
        # DLLs are caught before the ZIP is handed to a user.
        if ($env:OS -eq "Windows_NT") {
            $env:PATH = "$PackageRoot;$env:SystemRoot\System32;$env:SystemRoot"
        } else {
            $env:PATH = "${PackageRoot}:/usr/bin:/bin"
        }
        & $Exe @Arguments
        $commandSucceeded = $?
        $exitCode = $LASTEXITCODE
    } finally {
        $env:PATH = $previousPath
    }
    if ($null -eq $exitCode) {
        if (-not $commandSucceeded) {
            throw "Smoke command failed: $Exe $($Arguments -join ' ')"
        }
        return
    }
    if ($exitCode -ne 0) {
        throw "Smoke command failed with exit code ${LASTEXITCODE}: $Exe $($Arguments -join ' ')"
    }
}

function Assert-InspectReport {
    param(
        [string]$ReportPath,
        [string]$ExpectedFormat
    )

    if (-not (Test-Path $ReportPath)) {
        throw "Expected inspect report was not written: $ReportPath"
    }
    $report = Get-Content -LiteralPath $ReportPath -Raw | ConvertFrom-Json
    if ($report.detected_format -ne $ExpectedFormat) {
        throw "Expected detected_format=$ExpectedFormat in $ReportPath, got $($report.detected_format)"
    }
    $declaredPoints = [uint64]$report.declared_point_count
    $points = [uint64]$report.point_count
    $scans = [uint64]$report.scan_count
    if ($declaredPoints -eq 0 -and $points -eq 0 -and $scans -eq 0) {
        throw "Inspect report for $ExpectedFormat did not expose any points or scans. Rebuild with the current backend/preflight implementation: $ReportPath"
    }
}

$readme = @"
OPX Converter GUI Alpha
=======================

This is a portable Windows package for local OPX Converter GUI testing.

Included tools:
- opx-converter-gui.exe
- opx-converter.exe
- opx-import-pointcloud.exe
- optional diagnostics tools when present in the build:
  - opx-check-layout.exe
  - opx-benchmark.exe
- opx-validate.exe
- opx-info.exe

Usage:
1. Double-click opx-converter-gui.exe.
2. Select an input E57/LAS/LAZ/XYZ/CSV/PTS/PTX/PLY file.
3. Choose an output .opx path.
4. Click Convert.

CLI equivalents:
opx-converter scan.e57 scan.opx --preset viewer --chunk-size 250000 --validate --summary --report report.json
opx-converter input_folder output_folder --recursive --preset viewer --validate
opx-validate scan.opx
opx-info --summary scan.opx
opx-check-layout scan.opx --profile viewer
opx-benchmark scan.opx --stream-tiles 32 --viewer-point-budget 1000000 --viewer-tile-budget 512

Large E57 note:
This package workflow is intended to include the chunked large-E57 import fix.
For very large terrestrial scans, use --chunk-size to reduce the decoded chunk
working set. Check the conversion report against the source point count.

Backend DLL status detected during packaging:
- CMake build type: $(Format-BuildType $configuredBuildType)
- E57 CMake option: $(Format-ConfiguredStatus $configuredE57)
- E57 backend DLLs: $(if ($hasE57) { "included" } else { "not detected" })
- LAZ CMake option: $(Format-ConfiguredStatus $configuredLaz)
- LAZ backend DLLs: $(if ($hasLaz) { "included" } else { "not detected" })
- OPX ZSTD PointTile codec: $(if ($configuredZstd) { "enabled" } else { "disabled" })
- ZSTD runtime DLLs: $(if ($hasZstd) { "included (may be required by another backend)" } else { "not detected" })

Optional diagnostics tools:
- included: $(if ($copiedOptionalTools.Count -ne 0) { $copiedOptionalTools -join ", " } else { "none" })
- missing: $(if ($missingOptionalTools.Count -ne 0) { $missingOptionalTools -join ", " } else { "none" })

If E57, LAZ, or OPX ZSTD stream support was not enabled when CMake configured
the build, copying DLLs later cannot enable that backend or codec. Reconfigure
the build with -DOPX_ENABLE_E57=ON, -DOPX_ENABLE_LAZ=ON, or
-DOPX_ENABLE_ZSTD=ON, then rebuild and rerun this packaging script.

If a CMake option is ON but the corresponding DLLs are not detected in this
portable folder, the executable may fail on another machine. Keep the backend
DLLs next to the EXE or add their folder to PATH before launching.

Packaging smoke test:
Run this script with -SmokeTest to verify the portable EXEs and runtime DLLs:
powershell -ExecutionPolicy Bypass -File scripts/package_converter_gui.ps1 -BuildDir build-gui-release -SmokeTest

Optional backend smoke tests:
Add -E57SmokeFile C:\path\to\sample.e57 or -LazSmokeFile C:\path\to\sample.laz
to run converter inspect mode through the portable package. Inspect mode opens
the backend and records metadata without writing a full OPX output.

Known limitations:
- The GUI is still Alpha and delegates conversion to the OPX converter stack.
- The browser viewer is packaged separately.
- ZSTD-compressed OPX files are not yet decoded by the browser viewer.
"@

Set-Content -Path (Join-Path $PackageRoot "README_CONVERTER_GUI_ALPHA.txt") `
    -Value $readme -Encoding UTF8

if ($SmokeTest) {
    $smokeRoot = Join-Path $RepoRoot "build/converter-gui-package-smoke"
    if (Test-Path $smokeRoot) {
        Remove-Item -LiteralPath $smokeRoot -Recurse -Force
    }
    New-Item -ItemType Directory -Force -Path $smokeRoot | Out-Null

    $guiExe = Join-Path $PackageRoot "opx-converter-gui.exe"
    $converterExe = Join-Path $PackageRoot "opx-converter.exe"
    $validateExe = Join-Path $PackageRoot "opx-validate.exe"
    $infoExe = Join-Path $PackageRoot "opx-info.exe"
    $importExe = Join-Path $PackageRoot "opx-import-pointcloud.exe"

    Invoke-PackageCommand $guiExe @("--help")
    Invoke-PackageCommand $converterExe @("--help")
    Invoke-PackageCommand $validateExe @("--help")
    Invoke-PackageCommand $infoExe @("--help")
    Invoke-PackageCommand $importExe @("--help")

    $csvPath = Join-Path $smokeRoot "tiny.csv"
    $opxPath = Join-Path $smokeRoot "tiny.opx"
    $reportPath = Join-Path $smokeRoot "tiny_report.json"
    Set-Content -LiteralPath $csvPath -Encoding ASCII -Value @(
        "x,y,z,red,green,blue,intensity,classification",
        "0,0,0,65535,0,0,100,2",
        "1,0,0,0,65535,0,110,2",
        "0,1,0,0,0,65535,120,6"
    )

    Invoke-PackageCommand $converterExe @(
        $csvPath,
        $opxPath,
        "--preset",
        "viewer",
        "--validate",
        "--summary",
        "--report",
        $reportPath
    )
    Invoke-PackageCommand $validateExe @($opxPath)
    Invoke-PackageCommand $infoExe @($opxPath)

    if (-not [string]::IsNullOrWhiteSpace($E57SmokeFile)) {
        if (-not (Test-Path $E57SmokeFile)) {
            throw "E57 smoke file does not exist: $E57SmokeFile"
        }
        $e57Report = Join-Path $smokeRoot "e57_inspect_report.json"
        Invoke-PackageCommand $converterExe @(
            "--inspect",
            $E57SmokeFile,
            "--preset",
            "viewer",
            "--summary",
            "--report",
            $e57Report
        )
        Assert-InspectReport $e57Report "E57"
    }

    if (-not [string]::IsNullOrWhiteSpace($LazSmokeFile)) {
        if (-not (Test-Path $LazSmokeFile)) {
            throw "LAZ smoke file does not exist: $LazSmokeFile"
        }
        $lazReport = Join-Path $smokeRoot "laz_inspect_report.json"
        Invoke-PackageCommand $converterExe @(
            "--inspect",
            $LazSmokeFile,
            "--preset",
            "viewer",
            "--summary",
            "--report",
            $lazReport
        )
        Assert-InspectReport $lazReport "LAZ"
    }

    Write-Host "Smoke test output: $smokeRoot"
}

$manifestTools = @(
    @($tools | ForEach-Object { "$_.exe" }) +
    @($copiedOptionalTools.ToArray())
) | Sort-Object -Unique
$manifestMissingOptionalTools = @($missingOptionalTools.ToArray())
if ($manifestMissingOptionalTools.Count -gt 0) {
    $manifestMissingOptionalTools = @($manifestMissingOptionalTools | Sort-Object -Unique)
}
$manifestRuntimeDlls = @($copiedDlls.ToArray())
if ($manifestRuntimeDlls.Count -gt 0) {
    $manifestRuntimeDlls = @($manifestRuntimeDlls | Sort-Object -Unique)
}
$manifestDocs = @($copiedDocs.ToArray())
if ($manifestDocs.Count -gt 0) {
    $manifestDocs = @($manifestDocs | Sort-Object -Unique)
}

$packageManifest = [ordered]@{
    package = "OPX Converter GUI Alpha"
    build_dir = $BuildDir
    output_dir = $OutputDir
    zip_path = $ZipPath
cmake_options = [ordered]@{
        CMAKE_BUILD_TYPE = (Format-BuildType $configuredBuildType)
        OPX_ENABLE_E57 = (Format-ConfiguredStatus $configuredE57)
        OPX_ENABLE_LAZ = (Format-ConfiguredStatus $configuredLaz)
        OPX_ENABLE_ZSTD = (Format-ConfiguredStatus $configuredZstd)
    }
    backends = [ordered]@{
        e57_runtime_dlls_detected = $hasE57
        laz_runtime_dlls_detected = $hasLaz
        zstd_runtime_dlls_detected = $hasZstd
    }
    tools = $manifestTools
    missing_optional_tools = $manifestMissingOptionalTools
    runtime_dlls = $manifestRuntimeDlls
    docs = $manifestDocs
    smoke_test = [ordered]@{
        requested = [bool]$SmokeTest
        status = $(if ($SmokeTest) { "passed" } else { "not-run" })
        e57_inspect_requested = (-not [string]::IsNullOrWhiteSpace($E57SmokeFile))
        laz_inspect_requested = (-not [string]::IsNullOrWhiteSpace($LazSmokeFile))
    }
}

$packageManifest |
    ConvertTo-Json -Depth 6 |
    Set-Content -Path (Join-Path $PackageRoot "PACKAGE_MANIFEST.json") `
        -Encoding UTF8

if (Test-Path $PackageZip) {
    Remove-Item -LiteralPath $PackageZip -Force
}
$zipParent = Split-Path -Parent $PackageZip
if (-not [string]::IsNullOrWhiteSpace($zipParent)) {
    New-Item -ItemType Directory -Force -Path $zipParent | Out-Null
}
Compress-Archive -Path (Join-Path $PackageRoot "*") -DestinationPath $PackageZip -Force

$zipInfo = Get-Item $PackageZip
Write-Host "OPX Converter GUI package created."
Write-Host "Package folder: $PackageRoot"
Write-Host "ZIP: $PackageZip"
Write-Host "ZIP bytes: $($zipInfo.Length)"
Write-Host "Copied DLLs: $($copiedDlls -join ', ')"
Write-Host "Optional diagnostics tools included: $(if ($copiedOptionalTools.Count -ne 0) { $copiedOptionalTools -join ', ' } else { 'none' })"
Write-Host "Optional diagnostics tools missing: $(if ($missingOptionalTools.Count -ne 0) { $missingOptionalTools -join ', ' } else { 'none' })"
Write-Host "E57 CMake option: $(Format-ConfiguredStatus $configuredE57)"
Write-Host "E57 backend DLLs: $(if ($hasE57) { 'included' } else { 'not detected' })"
Write-Host "LAZ CMake option: $(Format-ConfiguredStatus $configuredLaz)"
Write-Host "LAZ backend DLLs: $(if ($hasLaz) { 'included' } else { 'not detected' })"
Write-Host "OPX ZSTD PointTile codec: $(if ($configuredZstd) { 'enabled' } else { 'disabled' })"
Write-Host "ZSTD runtime DLLs: $(if ($hasZstd) { 'included (may be required by another backend)' } else { 'not detected' })"
