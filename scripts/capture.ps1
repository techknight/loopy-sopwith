# Launch LoopyMSE with a ROM, optionally drive it with the keyboard, and
# collect the emulator's native F10 screenshots. Useful for checking rendering
# changes without having to flash a cart.
#
# LoopyMSE and the Casio Loopy BIOS are not part of this repository. Point
# -LoopyMSEPath at your own copy, or set the LOOPYMSE_PATH environment
# variable. The folder is expected to contain LoopyMSE.exe
# (https://github.com/techknight/LoopyMSE) and the two BIOS files.
#
# Usage:
#   ./scripts/capture.ps1 -Rom ..\LoopySopwith.bin -Out title.png
#   ./scripts/capture.ps1 -Rom ..\LoopySopwith.bin -Keys "ENTER,ENTER,W:3000,LEFT:900" -Shots 3
#
# Keys are comma separated, from: ENTER UP DOWN LEFT RIGHT Z X C V Q W
# (LoopyMSE's defaults: Enter=Start, Z=A, X=B, C=C, V=D, Q=L, W=R).
# Append ":milliseconds" to hold a key longer, e.g. "RIGHT:2000".

param(
    [Parameter(Mandatory = $true)]
    [string]$Rom,
    [string]$LoopyMSEPath = $env:LOOPYMSE_PATH,
    [string]$Bios = "hd6437021.lsi302",
    [string]$SoundBios = "hn62434fa.lsi352",
    [int]$WaitSeconds = 8,
    [string]$Out = "shot.png",
    [string]$Keys = "",
    # Take a burst of frames instead of one, so motion is visible. Files are
    # named <Out-basename>_1.png, _2.png, ...
    [int]$Shots = 1,
    [int]$ShotIntervalMs = 700,
    # Extra seconds to let the game run after the last key before the
    # screenshots. The default matches a menu press; a sticker print blocks
    # the game for ~6 seconds plus its status message, so pass 10 or more
    # when the key sequence ends in a print confirm.
    [int]$SettleSeconds = 2
)

$sig = @'
[DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hWnd, uint Msg, UIntPtr wParam, IntPtr lParam);
[DllImport("user32.dll")] public static extern uint MapVirtualKey(uint uCode, uint uMapType);
'@
if (-not ("Win32Cap" -as [type])) {
    Add-Type -MemberDefinition $sig -Name Win32Cap -Namespace ""
}

# Resolve the ROM before changing directory, so relative paths work. The
# emulator writes screenshots and the .sav next to the ROM.
$romFull = (Resolve-Path -LiteralPath $Rom -ErrorAction Stop).Path
$romDir = Split-Path $romFull -Parent

if (-not $LoopyMSEPath) { $LoopyMSEPath = Join-Path $PSScriptRoot "..\..\LoopyMSE" }
if (-not (Test-Path (Join-Path $LoopyMSEPath "LoopyMSE.exe"))) {
    Write-Error "LoopyMSE.exe not found in '$LoopyMSEPath'. Pass -LoopyMSEPath or set LOOPYMSE_PATH."
    exit 1
}

$outDir = Get-Location
Set-Location $LoopyMSEPath
$launched = Get-Date

# -v so the [Serial]/[Timer]/[Video] peripheral logs appear in cap_out.txt;
# without it only INFO and up is printed.
$p = Start-Process -FilePath .\LoopyMSE.exe `
    -ArgumentList "`"$romFull`"", '--bios', "`"$Bios`"", '--sound_bios', "`"$SoundBios`"", '-v' `
    -RedirectStandardOutput cap_out.txt -RedirectStandardError cap_err.txt `
    -PassThru -NoNewWindow

Start-Sleep -Seconds 3
try { $p.WaitForInputIdle(3000) | Out-Null } catch {}

# Give the ROM time to boot and draw.
Start-Sleep -Seconds $WaitSeconds

if ($p.HasExited) {
    Write-Output "EMULATOR EXITED EARLY code=$($p.ExitCode)"
    Get-Content cap_err.txt -ErrorAction SilentlyContinue | Select-Object -First 10
    Get-Content cap_out.txt -ErrorAction SilentlyContinue | Select-Object -Last 10
    Set-Location $outDir
    exit 1
}

$p.Refresh()
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) {
    Write-Output "NO WINDOW HANDLE"
    $p.Kill(); Set-Location $outDir; exit 1
}

# Keys are posted straight to the emulator window with PostMessage, so the
# window does not need (or take) keyboard focus -- runs are immune to whoever
# is typing elsewhere on the machine. SDL reads the scancode out of lParam,
# so it is filled in from the virtual key. The game samples the pad once per
# field, so hold each key long enough to be seen.
$vk = @{
    'ENTER' = 0x0D; 'UP' = 0x26; 'DOWN' = 0x28; 'LEFT' = 0x25; 'RIGHT' = 0x27
    'Z' = 0x5A; 'X' = 0x58; 'C' = 0x43; 'V' = 0x56; 'Q' = 0x51; 'W' = 0x57
}
$WM_KEYDOWN = 0x100
$WM_KEYUP = 0x101

function Send-Key([int]$code, [int]$holdMs) {
    $scan = [Win32Cap]::MapVirtualKey([uint32]$code, 0)
    # Arrow keys carry the extended-key bit.
    $ext = 0
    if ($code -in 0x25, 0x26, 0x27, 0x28) { $ext = 1 }
    $lpDown = [IntPtr] (1 -bor ($scan -shl 16) -bor ($ext -shl 24))
    $lpUp = [IntPtr] (1 -bor ($scan -shl 16) -bor ($ext -shl 24) -bor 0xC0000000)
    [Win32Cap]::PostMessage($h, $WM_KEYDOWN, [UIntPtr][uint32]$code, $lpDown) | Out-Null
    Start-Sleep -Milliseconds $holdMs
    [Win32Cap]::PostMessage($h, $WM_KEYUP, [UIntPtr][uint32]$code, $lpUp) | Out-Null
    Start-Sleep -Milliseconds 250
}

if ($Keys -ne "") {
    foreach ($k in $Keys.Split(',')) {
        $name = $k.Trim().ToUpper()
        $hold = 200
        if ($name -match '^(.*):(\d+)$') { $name = $Matches[1]; $hold = [int]$Matches[2] }
        if ($vk.ContainsKey($name)) {
            Send-Key $vk[$name] $hold
        } else {
            Write-Output "unknown key: $name"
        }
    }
}
Start-Sleep -Seconds $SettleSeconds

# F10 makes the emulator write an exact-pixel PNG of the raw video buffer
# next to the ROM (loopymse_<timestamp>_<n>.png). With correct_aspect_ratio
# enabled in loopymse.ini each press writes a second, aspect-corrected PNG.
for ($s = 1; $s -le $Shots; $s++) {
    Send-Key 0x79 60
    if ($s -lt $Shots) { Start-Sleep -Milliseconds $ShotIntervalMs }
}
Start-Sleep -Milliseconds 500

# Close the window (SDL_QUIT) so the emulator shuts down cleanly and commits
# the .sav; hard-kill only if it doesn't exit.
$p.CloseMainWindow() | Out-Null
if (-not $p.WaitForExit(3000)) { $p.Kill() }

# Collect the screenshots into the requested names.
$taken = @(Get-ChildItem -Path $romDir -Filter 'loopymse_*.png' -ErrorAction SilentlyContinue |
    Where-Object { $_.LastWriteTime -gt $launched } |
    Sort-Object LastWriteTime, Name)
$base = [System.IO.Path]::GetFileNameWithoutExtension($Out)
$ext = [System.IO.Path]::GetExtension($Out)

if ($taken.Count -eq 0) {
    Write-Output "NO SCREENSHOTS CAPTURED"
    Set-Location $outDir
    exit 1
}
$i = 1
foreach ($f in $taken) {
    $name = if ($Shots -eq 1 -and $taken.Count -eq 1) { $Out } else { "${base}_${i}${ext}" }
    Move-Item -LiteralPath $f.FullName -Destination (Join-Path $outDir $name) -Force
    Write-Output "saved $name"
    $i++
}
Set-Location $outDir
