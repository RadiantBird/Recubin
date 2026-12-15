param(
    [string]$Studio = '',
    [string]$OutputDirectory = ''
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '../../..')).Path
if (!$Studio) { $Studio = Join-Path $repo 'build/windows/x64/release/Recubin.exe' }
if (!$OutputDirectory) { $OutputDirectory = Join-Path $repo 'build/sdl-gpu-validation/item3-studio' }
$Studio = (Resolve-Path -LiteralPath $Studio).Path
[void][IO.Directory]::CreateDirectory($OutputDirectory)
$OutputDirectory = (Resolve-Path -LiteralPath $OutputDirectory).Path
$settings = Join-Path $OutputDirectory 'settings.yaml'
$layout = Join-Path $OutputDirectory 'layout.ini'
@'
{Panels: {Explorer: true, Properties: false, Viewport: true, ContentBrowser: false, Console: true, Animation: false, Profiler: false, AudioDebug: false}, Preferences: {PhysicsDebug: false, RenderingDebug: false, VSync: true, Language: EN, Theme: Classic, Camera: {Pos: [0, 3, 8], Rot: [0, 0, 0, 1]}, SnapTranslate: false, SnapTranslateVal: 1, SnapRotate: false, SnapRotateVal: 15, SnapScale: false, SnapScaleVal: 1, CollisionFit: true, SurfaceDrag: true, GizmoSize: 0.2, GizmoOp: 7, GizmoMode: 1, MultiResizeMode: Individual, SelectOnly: false, ToolNone: false, PlayMode: Normal, NetworkClientCount: 2}}
'@ | Set-Content -LiteralPath $settings -Encoding utf8
@'
[Window][###Explorer]
Pos=10,100
Size=370,650
Collapsed=0

[Window][###Viewport]
Pos=390,100
Size=650,500
Collapsed=0

[Window][###Properties]
Pos=1050,100
Size=530,700
Collapsed=0

[Window][###Console]
Pos=100,520
Size=700,300
Collapsed=0

[Window][###SecVP_1]
Pos=100,100
Size=640,480
Collapsed=0
'@ | Set-Content -LiteralPath $layout -Encoding ascii

# Detached viewports require a visible Studio window. The opt-in lifecycle
# probe exercises SDL window operations. OS IME and monitor transitions remain manual.
foreach ($driver in @('vulkan', 'direct3d12')) {
    $capture = Join-Path $OutputDirectory "detached-$driver.png"
    $info = [Diagnostics.ProcessStartInfo]::new()
    $info.FileName = $Studio
    $info.WorkingDirectory = $repo
    $info.UseShellExecute = $false
    $info.EnvironmentVariables['RECUBIN_VALIDATE_SDL_WINDOW_LIFECYCLE'] = '1'
    $info.RedirectStandardInput = $true
    $info.RedirectStandardOutput = $true
    $info.RedirectStandardError = $true
    $scene = Join-Path $PSScriptRoot 'scene.yaml'
    $info.Arguments = "--gpu-driver=$driver --ui-automation --ui-automation-scene `"$scene`" --ui-automation-settings `"$settings`" --ui-automation-layout `"$layout`""
    $process = [Diagnostics.Process]::new()
    $process.StartInfo = $info
    [void]$process.Start()
    $stdout = $process.StandardOutput.ReadToEndAsync()
    $stderr = $process.StandardError.ReadToEndAsync()
    try {
        foreach ($command in @('wait_frames 60', 'wait Console/SystemFilter 120',
            'click Console/SystemFilter', 'wait_frames 10', 'state', 'key Ctrl+N', 'wait_frames 10', 'state',
            "capture_window `"Viewport: Workspace`" `"$capture`"",
            'wait_frames 30', 'state', 'quit')) {
            $process.StandardInput.WriteLine($command)
        }
        $process.StandardInput.Flush()
        if (!$process.WaitForExit(30000)) { throw "Studio timed out on $driver" }
        $log = $stdout.Result
        $log | Set-Content -LiteralPath (Join-Path $OutputDirectory "detached-$driver.log")
        $states = @([regex]::Matches($log, '(?m)^\[UIAUTO\] OK state (.+)$') | ForEach-Object {
            $_.Groups[1].Value | ConvertFrom-Json
        })
        if ($process.ExitCode -ne 0 -or $log.Contains('[UIAUTO] ERROR') -or
            !$log.Contains('[UIAUTO] OK capture') -or
            !$log.Contains('SDL detached window resize/minimize/restore and relative mode state validation passed') -or
            $states.Count -ne 3 -or !$states[0].wantTextInput -or !$states[1].wantTextInput -or
            $states[0].textValues.'Console/SystemFilter' -ne '日本語' -or
            !($states[1].windows -contains '###SecVP_1') -or ($states[2].windows -contains '###SecVP_1') -or
            !(Test-Path -LiteralPath $capture)) {
            throw "Detached capture failed on $driver (exit $($process.ExitCode)). $($stderr.Result) $log"
        }
        Write-Host "Detached capture passed: $driver"
    } finally {
        if (!$process.HasExited) { $process.Kill() }
        $process.Dispose()
    }
}
