param(
    [string]$OpxFile,
    [string]$BuildDir = "build",
    [string]$ViewerDir = "viewer",
    [string]$OutputDir = "build/large-workflow-check",
    [int]$StreamTiles = 32,
    [int]$ViewerTileBudget = 96,
    [int]$ViewerPointBudget = 1000000,
    [ValidateRange(1, 1048576)]
    [int]$ViewerPayloadBudgetMb = 128,
    [ValidateSet("auto", "full", "coarse")]
    [string]$ViewerLodMode = "auto",
    [switch]$ViewerSmoke,
    [switch]$AllowViewerWarnings,
    [switch]$Help
)

if ($Help) {
    Write-Host "Usage: powershell -ExecutionPolicy Bypass -File scripts/run_large_opx_workflow_check.ps1 -OpxFile scan.opx [options]"
    Write-Host "Options:"
    Write-Host "  -BuildDir build"
    Write-Host "  -ViewerDir viewer"
    Write-Host "  -OutputDir build/large-workflow-check"
    Write-Host "  -StreamTiles 32"
    Write-Host "  -ViewerTileBudget 96"
    Write-Host "  -ViewerPointBudget 1000000"
    Write-Host "  -ViewerPayloadBudgetMb 128"
    Write-Host "  -ViewerLodMode auto|full|coarse"
    Write-Host "  -ViewerSmoke"
    Write-Host "  -AllowViewerWarnings"
    exit 0
}

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($OpxFile)) {
    throw "OpxFile is required. Run with -Help for usage."
}

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path

function Resolve-RepoPath {
    param([string]$Path)

    if ([IO.Path]::IsPathRooted($Path)) {
        return $Path
    }
    return Join-Path $RepoRoot $Path
}

$BuildRoot = Resolve-RepoPath $BuildDir
$ViewerRoot = Resolve-RepoPath $ViewerDir
$OutputRoot = Resolve-RepoPath $OutputDir
$InputPath = (Resolve-Path $OpxFile).Path

function Find-Exe {
    param([string]$Name)

    $candidatePaths = @(
        (Join-Path $BuildRoot "$Name.exe"),
        (Join-Path $BuildRoot "$Name"),
        (Join-Path $BuildRoot "tools/$Name/$Name.exe"),
        (Join-Path $BuildRoot "tools/$Name/$Name")
    )

    foreach ($candidate in $candidatePaths) {
        if (Test-Path $candidate) {
            return (Resolve-Path $candidate).Path
        }
    }

    $found = Get-ChildItem -Path $BuildRoot -Filter "$Name*" -Recurse -File -ErrorAction SilentlyContinue |
        Where-Object { $_.Name -eq "$Name.exe" -or $_.Name -eq $Name } |
        Select-Object -First 1
    if ($null -eq $found) {
        throw "Required tool was not found under ${BuildRoot}: $Name"
    }
    return $found.FullName
}

function Get-CMakeCacheValue {
    param([string]$Name)

    $cachePath = Join-Path $BuildRoot "CMakeCache.txt"
    if (-not (Test-Path $cachePath)) {
        return $null
    }
    $line = Get-Content -LiteralPath $cachePath |
        Where-Object { $_ -match "^$([regex]::Escape($Name)):" } |
        Select-Object -First 1
    if ($null -eq $line) {
        return $null
    }
    $equals = $line.IndexOf("=")
    if ($equals -lt 0) {
        return $null
    }
    return $line.Substring($equals + 1)
}

function Add-RuntimeDir {
    param(
        [System.Collections.Generic.List[string]]$Dirs,
        [string]$Path
    )

    if ([string]::IsNullOrWhiteSpace($Path)) {
        return
    }
    if (Test-Path $Path) {
        $resolved = (Resolve-Path $Path).Path
        if (-not $Dirs.Contains($resolved)) {
            $Dirs.Add($resolved)
        }
    }
}

function Get-ToolRuntimePath {
    $dirs = New-Object System.Collections.Generic.List[string]
    Add-RuntimeDir $dirs $BuildRoot
    Add-RuntimeDir $dirs (Join-Path $BuildRoot "bin")
    Add-RuntimeDir $dirs (Join-Path $BuildRoot "package-install/bin")

    $cmakePrefixPath = Get-CMakeCacheValue "CMAKE_PREFIX_PATH"
    if (-not [string]::IsNullOrWhiteSpace($cmakePrefixPath)) {
        foreach ($prefix in ($cmakePrefixPath -split ';')) {
            if ([string]::IsNullOrWhiteSpace($prefix)) {
                continue
            }
            Add-RuntimeDir $dirs (Join-Path $prefix "bin")
        }
    }

    foreach ($cacheName in @(
            "OPX_LASZIP_LIBRARY",
            "XercesC_LIBRARY_RELEASE",
            "XercesC_LIBRARY_DEBUG")) {
        $libraryPath = Get-CMakeCacheValue $cacheName
        if ([string]::IsNullOrWhiteSpace($libraryPath) -or
            $libraryPath.EndsWith("-NOTFOUND")) {
            continue
        }
        $libraryDir = Split-Path -Parent $libraryPath
        Add-RuntimeDir $dirs $libraryDir
        if ((Split-Path -Leaf $libraryDir) -eq "lib") {
            Add-RuntimeDir $dirs (Join-Path (Split-Path -Parent $libraryDir) "bin")
        }
    }

    if ($dirs.Count -eq 0) {
        return ""
    }
    return ($dirs.ToArray() -join [IO.Path]::PathSeparator)
}

$ToolRuntimePath = Get-ToolRuntimePath

function Invoke-LoggedCommand {
    param(
        [string]$Label,
        [string]$LogPath,
        [string]$Exe,
        [string[]]$Arguments
    )

    Write-Host "[$Label] $Exe $($Arguments -join ' ')"
    $oldErrorActionPreference = $ErrorActionPreference
    $oldPath = $env:PATH
    $ErrorActionPreference = "Continue"
    try {
        if (-not [string]::IsNullOrWhiteSpace($ToolRuntimePath)) {
            $env:PATH = "$ToolRuntimePath$([IO.Path]::PathSeparator)$oldPath"
        }
        $output = & $Exe @Arguments 2>&1
        $exitCode = $LASTEXITCODE
    } finally {
        $env:PATH = $oldPath
        $ErrorActionPreference = $oldErrorActionPreference
    }
    $outputText = $output | ForEach-Object {
        if ($_ -is [System.Management.Automation.ErrorRecord]) {
            $_.Exception.Message
        } else {
            [string]$_
        }
    }
    $outputText | Set-Content -LiteralPath $LogPath -Encoding UTF8
    if ($exitCode -ne 0) {
        $tail = ($outputText | Select-Object -Last 40) -join [Environment]::NewLine
        throw "$Label failed with exit code $exitCode. Log: $LogPath`n$tail"
    }
}

function Assert-LogContains {
    param(
        [string]$LogPath,
        [string]$ExpectedText,
        [string]$FailureMessage
    )

    if (-not (Select-String -LiteralPath $LogPath -Pattern $ExpectedText -SimpleMatch -Quiet)) {
        throw "$FailureMessage Log: $LogPath"
    }
}

function Assert-PositiveJsonField {
    param(
        $Object,
        [string]$FieldName,
        [string]$Description
    )

    if ($null -eq $Object.$FieldName) {
        throw "Benchmark JSON is missing ${Description}: $FieldName"
    }
    $value = [double]$Object.$FieldName
    if ([double]::IsNaN($value) -or [double]::IsInfinity($value) -or $value -le 0) {
        throw "Benchmark JSON field ${FieldName} must be positive for this workflow check; got $($Object.$FieldName)."
    }
}

if (-not (Test-Path $InputPath)) {
    throw "OPX file does not exist: $InputPath"
}

if (-not (Test-Path $BuildRoot)) {
    throw "Build directory does not exist: $BuildRoot"
}

New-Item -ItemType Directory -Force -Path $OutputRoot | Out-Null

$validateExe = Find-Exe "opx-validate"
$layoutExe = Find-Exe "opx-check-layout"
$benchmarkExe = Find-Exe "opx-benchmark"

$baseName = [IO.Path]::GetFileNameWithoutExtension($InputPath)
$validateLog = Join-Path $OutputRoot "${baseName}_validate.txt"
$layoutLog = Join-Path $OutputRoot "${baseName}_layout_viewer.txt"
$benchmarkJson = Join-Path $OutputRoot "${baseName}_benchmark.json"
$benchmarkLog = Join-Path $OutputRoot "${baseName}_benchmark.txt"
$viewerSmokeLog = Join-Path $OutputRoot "${baseName}_viewer_range_smoke.txt"
$summaryJson = Join-Path $OutputRoot "${baseName}_workflow_summary.json"

$started = Get-Date

Invoke-LoggedCommand "validate" $validateLog $validateExe @($InputPath)
Invoke-LoggedCommand "layout" $layoutLog $layoutExe @($InputPath, "--profile", "viewer")
if (-not $AllowViewerWarnings) {
    Assert-LogContains `
        $layoutLog `
        "viewer_ready: yes" `
        "Viewer profile check did not report viewer_ready: yes."
}
Invoke-LoggedCommand "benchmark" $benchmarkLog $benchmarkExe @(
    $InputPath,
    "--stream-tiles",
    [string]$StreamTiles,
    "--viewer-point-budget",
    [string]$ViewerPointBudget,
    "--viewer-tile-budget",
    [string]$ViewerTileBudget,
    "--viewer-payload-budget-mb",
    [string]$ViewerPayloadBudgetMb,
    "--json",
    $benchmarkJson
)

$viewerSmokeStatus = "not-run"
if ($ViewerSmoke) {
    if (-not (Test-Path $ViewerRoot)) {
        throw "Viewer directory does not exist: $ViewerRoot"
    }
    $oldMaxTiles = $env:OPX_VIEWER_SMOKE_MAX_TILES
    $oldMaxPoints = $env:OPX_VIEWER_SMOKE_MAX_POINTS
    $oldLodMode = $env:OPX_VIEWER_SMOKE_LOD_MODE
    $oldPayloadBudget = $env:OPX_VIEWER_SMOKE_MAX_PAYLOAD_MB
    $oldExpectParallel = $env:OPX_VIEWER_SMOKE_EXPECT_PARALLEL
    try {
        $env:OPX_VIEWER_SMOKE_MAX_TILES = [string]$ViewerTileBudget
        $env:OPX_VIEWER_SMOKE_MAX_POINTS = [string]$ViewerPointBudget
        $env:OPX_VIEWER_SMOKE_LOD_MODE = $ViewerLodMode
        $env:OPX_VIEWER_SMOKE_MAX_PAYLOAD_MB = [string]$ViewerPayloadBudgetMb
        $env:OPX_VIEWER_SMOKE_EXPECT_PARALLEL = if ($ViewerTileBudget -gt 1) { "1" } else { "0" }
        Invoke-LoggedCommand "viewer-range-smoke" $viewerSmokeLog "npm.cmd" @(
            "--prefix",
            $ViewerRoot,
            "run",
            "smoke:opx-range",
            "--",
            $InputPath
        )
        $viewerSmokeStatus = "passed"
    } finally {
        $env:OPX_VIEWER_SMOKE_MAX_TILES = $oldMaxTiles
        $env:OPX_VIEWER_SMOKE_MAX_POINTS = $oldMaxPoints
        $env:OPX_VIEWER_SMOKE_LOD_MODE = $oldLodMode
        $env:OPX_VIEWER_SMOKE_MAX_PAYLOAD_MB = $oldPayloadBudget
        $env:OPX_VIEWER_SMOKE_EXPECT_PARALLEL = $oldExpectParallel
    }
}

$benchmark = Get-Content -LiteralPath $benchmarkJson -Raw | ConvertFrom-Json
Assert-PositiveJsonField $benchmark "tile_count" "tile count"
Assert-PositiveJsonField $benchmark "point_count" "point count"
Assert-PositiveJsonField $benchmark "point_tile_payload_bytes" "PointTile payload bytes"
Assert-PositiveJsonField $benchmark "largest_point_tile_payload_bytes" "largest PointTile payload size"
Assert-PositiveJsonField $benchmark "selected_viewer_overview_payload_bytes" "selected Viewer overview payload size"
Assert-PositiveJsonField $benchmark "streamed_payload_bytes" "streamed PointTile payload bytes"
$completed = Get-Date

$summary = [ordered]@{
    opx_file = [IO.Path]::GetFileName($InputPath)
    file_size_bytes = (Get-Item -LiteralPath $InputPath).Length
    started_utc = $started.ToUniversalTime().ToString("o")
    completed_utc = $completed.ToUniversalTime().ToString("o")
    elapsed_seconds = [Math]::Round(($completed - $started).TotalSeconds, 3)
    output_dir = $OutputDir
    validate_log = [IO.Path]::GetFileName($validateLog)
    layout_log = [IO.Path]::GetFileName($layoutLog)
    benchmark_json = [IO.Path]::GetFileName($benchmarkJson)
    benchmark_log = [IO.Path]::GetFileName($benchmarkLog)
    viewer_smoke_log = $(if ($ViewerSmoke) { [IO.Path]::GetFileName($viewerSmokeLog) } else { $null })
    viewer_smoke_status = $viewerSmokeStatus
    viewer_point_budget = $ViewerPointBudget
    viewer_tile_budget = $ViewerTileBudget
    viewer_payload_budget_mb = $ViewerPayloadBudgetMb
    viewer_lod_mode = $ViewerLodMode
    viewer_ready_required = (-not [bool]$AllowViewerWarnings)
    benchmark = [ordered]@{
        tile_count = $benchmark.tile_count
        point_count = $benchmark.point_count
        point_tile_payload_bytes = $benchmark.point_tile_payload_bytes
        average_point_tile_payload_bytes = $benchmark.average_point_tile_payload_bytes
        largest_point_tile_payload_bytes = $benchmark.largest_point_tile_payload_bytes
        selected_viewer_overview_tiles = $benchmark.selected_viewer_overview_tiles
        selected_viewer_overview_payload_bytes = $benchmark.selected_viewer_overview_payload_bytes
        estimated_viewer_overview_point_count = $benchmark.estimated_viewer_overview_point_count
        estimated_viewer_overview_decoded_stream_bytes = $benchmark.estimated_viewer_overview_decoded_stream_bytes
        estimated_viewer_overview_gpu_buffer_bytes = $benchmark.estimated_viewer_overview_gpu_buffer_bytes
        estimated_viewer_overview_memory_bytes = $benchmark.estimated_viewer_overview_memory_bytes
        estimated_viewer_decoded_stream_bytes = $benchmark.estimated_viewer_decoded_stream_bytes
        estimated_viewer_gpu_buffer_bytes = $benchmark.estimated_viewer_gpu_buffer_bytes
        estimated_viewer_memory_bytes = $benchmark.estimated_viewer_memory_bytes
        open_seconds = $benchmark.open_seconds
        stream_seconds = $benchmark.stream_seconds
        streamed_payload_bytes = $benchmark.streamed_payload_bytes
        stream_payload_mib_per_second = $benchmark.stream_payload_mib_per_second
        stream_points_per_second = $benchmark.stream_points_per_second
    }
}

$summary |
    ConvertTo-Json -Depth 6 |
    Set-Content -LiteralPath $summaryJson -Encoding UTF8

Write-Host "Large OPX workflow check passed."
Write-Host "Summary: $summaryJson"
Write-Host "Benchmark: $benchmarkJson"
Write-Host "Viewer smoke: $viewerSmokeStatus"
