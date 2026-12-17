# Compares GameComXrd with James McKay's GAMECOM.EXE (29/12/1998) on Windows.
# Nothing from the old emulator or the ROMs is written to the repository; everything happens in WorkDir.
[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$OldRoot,
    [string]$Rom,
    [ValidateSet('all','logo','menu','game')][string]$Scene = 'all',
    [string]$WorkDir = (Join-Path $PSScriptRoot '..\build\reference'),
    [string]$Cli = (Join-Path $PSScriptRoot '..\build\cli\gamecom-cli.exe'),
    [string]$Bios = (Join-Path $PSScriptRoot '..\bios\boot.rom'),
    [string]$Comparator = (Join-Path $PSScriptRoot '..\build\tests\reference_compare.exe'),
    [double]$MenuTolerance = 0.005,
    [double]$GameTolerance = 0.005,
    [int]$CaptureCount = 30,
    [int]$CaptureInterval = 2,
    [switch]$KeepOldRunning
)
$ErrorActionPreference = 'Stop'
$OldRoot = (Resolve-Path $OldRoot).Path
if (-not $Rom) { $Rom = Join-Path $OldRoot 'Roms\Sonic Jam.bin' }
$Rom = (Resolve-Path $Rom).Path
$Cli = (Resolve-Path $Cli).Path
$Bios = (Resolve-Path $Bios).Path
$Comparator = (Resolve-Path $Comparator).Path
New-Item -ItemType Directory $WorkDir -Force | Out-Null
$WorkDir = (Resolve-Path $WorkDir).Path

Add-Type -TypeDefinition @'
using System;
using System.Text;
using System.Runtime.InteropServices;
public static class RefWin {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr lp);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindowEx(IntPtr p, IntPtr a, string c, string t);
  [DllImport("user32.dll", CharSet=CharSet.Unicode, EntryPoint="SendMessageW")] public static extern IntPtr SetText(IntPtr h, uint m, IntPtr w, string l);
  [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, uint x, uint y, uint d, UIntPtr e);
  [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e);
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left,Top,Right,Bottom; }
  public static string Text(IntPtr h) { var s=new StringBuilder(512); GetWindowText(h,s,512); return s.ToString(); }
}
'@

function Get-OldWindows([int]$ProcessId) {
    $script:refWindows = @()
    [RefWin]::EnumWindows({ param($h,$l)
        $owner = 0
        [void][RefWin]::GetWindowThreadProcessId($h, [ref]$owner)
        if ($owner -eq $ProcessId) { $script:refWindows += $h }
        return $true
    }, [IntPtr]::Zero) | Out-Null
    $script:refWindows
}
function Get-OldWindow([int]$ProcessId, [string]$Title) {
    Get-OldWindows $ProcessId | Where-Object { [RefWin]::Text($_) -like $Title } | Select-Object -First 1
}
function Get-Rect($Handle) {
    $r = New-Object RefWin+RECT
    [void][RefWin]::GetWindowRect($Handle, [ref]$r)
    $r
}
function Invoke-OldMenu($Handle, [int]$Command) {
    [void][RefWin]::PostMessage($Handle, 0x111, [IntPtr]$Command, [IntPtr]::Zero)
}
function Click-Old([int]$X, [int]$Y) {
    [void][RefWin]::SetCursorPos($X, $Y)
    Start-Sleep -Milliseconds 100
    [RefWin]::mouse_event(2, 0, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 100
    [RefWin]::mouse_event(4, 0, 0, 0, [UIntPtr]::Zero)
}
function Press-OldKey($Handle, [byte]$Key) {
    [void][RefWin]::SetForegroundWindow($Handle)
    Start-Sleep -Milliseconds 200
    [RefWin]::keybd_event($Key, 0, 0, [UIntPtr]::Zero)
    Start-Sleep -Milliseconds 100
    [RefWin]::keybd_event($Key, 0, 2, [UIntPtr]::Zero)
}
function Set-FileNameAndAccept($Dialog, [string]$Path) {
    $combo = [RefWin]::GetDlgItem($Dialog, 1148)
    $edit = [RefWin]::FindWindowEx($combo, [IntPtr]::Zero, 'Edit', $null)
    if ($edit -eq [IntPtr]::Zero) {
        $inner = [RefWin]::FindWindowEx($combo, [IntPtr]::Zero, 'ComboBox', $null)
        $edit = [RefWin]::FindWindowEx($inner, [IntPtr]::Zero, 'Edit', $null)
    }
    if ($edit -eq [IntPtr]::Zero) { throw 'The old file dialog has no filename edit' }
    [void][RefWin]::SetText($edit, 0x000C, [IntPtr]::Zero, $Path)
    [void][RefWin]::SendMessage([RefWin]::GetDlgItem($Dialog, 1), 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
}
function Save-OldPcx([int]$ProcessId, $Main, [string]$Name) {
    Press-OldKey $Main 0x7B  # F12, with F12PCX=Single in gamecom.ini
    Start-Sleep 2
    $pcx = Get-ChildItem (Join-Path $WorkDir 'S*.PCX') | Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if (-not $pcx) { throw 'The old emulator did not write a PCX' }
    Copy-Item $pcx.FullName (Join-Path $WorkDir "$Name.pcx") -Force
}
function Get-PcxWidth([string]$Path) {
    $bytes = [IO.File]::ReadAllBytes($Path)
    return [BitConverter]::ToUInt16($bytes, 8) - [BitConverter]::ToUInt16($bytes, 4) + 1
}

# Turn any layout accepted by GameComCore into the old emulator's flat physical view at 0x40000.
function Copy-CartForOld([string]$Source, [string]$Destination) {
    # The same mapping as Core::cartByte: what the console reads at an address, for the 0x40000..0x1FFFFF cartridge window.
    $data = [IO.File]::ReadAllBytes($Source)
    $ascii = [Text.Encoding]::ASCII
    $padded = $data.Length -ge 0x4000E -and $ascii.GetString($data, 0x40005, 9) -eq 'TigerDMGC'
    $raw = $data.Length -ge 14 -and $ascii.GetString($data, 5, 9) -eq 'TigerDMGC'
    if (-not $padded -and -not $raw) { throw "No TigerDMGC header in $Source" }
    $mask = 1
    while ($mask -lt $data.Length) { $mask *= 2 }
    $mask -= 1
    $chip = ($data.Length -band ($data.Length - 1)) -eq 0
    $base = if ($padded -or $chip) { 0 } else { 0x40000 }   # unpadded dumps start at the cartridge window
    $cart = New-Object byte[] 0x1C0000
    for ($i = 0; $i -lt $cart.Length; ++$i) {
        $offset = (0x40000 + $i - $base) -band $mask
        $cart[$i] = if ($offset -lt $data.Length) { $data[$offset] } else { 0xFF }
    }
    [IO.File]::WriteAllBytes($Destination, $cart)
}

# The two emulators run at unrelated speeds, so a given moment of one has no fixed counterpart in the other. The old
# emulator is photographed every couple of seconds and each scene of ours must be found among those photographs.
$sceneFrames = @{
    logo = 300, 340, 380, 420, 460, 500, 540, 580   # the Tiger copyright screen: a still picture
    menu = 600, 620, 640, 660, 680, 700, 720, 740, 760, 780   # the BIOS menu, whose icons wobble
    game = 1100, 1150, 1200, 1250, 1300, 1350, 1400, 1450, 1500   # after the Cartridge icon was touched
}
$sceneTolerance = @{ logo = 0.0; menu = $MenuTolerance; game = $GameTolerance }

function Dump-OurFrames([string[]]$Scenes) {
    $frames = $Scenes | ForEach-Object { $sceneFrames[$_] } | Sort-Object -Unique
    $dumps = ($frames | ForEach-Object { "--dump-frame ${_}:`"$(Join-Path $WorkDir "ours_$_.bmp")`"" }) -join ' '
    $arguments = "--bios `"$Bios`" --frames $(($frames | Measure-Object -Maximum).Maximum + 1) --cart `"$Rom`" --fixed-rtc --touch 650-680:40,40 --quiet $dumps"
    $process = Start-Process $Cli -ArgumentList $arguments -WorkingDirectory (Split-Path $Cli) -Wait -PassThru -WindowStyle Hidden
    if ($process.ExitCode -ne 0) { throw "gamecom-cli failed ($($process.ExitCode))" }
}

function Get-Difference([string]$OldPcx, [string]$NewBmp) {
    $text = & $Comparator --old $OldPcx --new $NewBmp --max-different 1
    if ($text -match 'different=\d+ \(([\d.]+)\)') { return [double]$Matches[1] }
    throw "Unexpected comparator output: $text"
}

function Compare-Scene([string]$Name, [string[]]$Captures) {
    $best = 2.0; $bestOld = ''; $bestFrame = 0
    foreach ($capture in $Captures) {
        foreach ($frame in $sceneFrames[$Name]) {
            $ratio = Get-Difference $capture (Join-Path $WorkDir "ours_$frame.bmp")
            if ($ratio -lt $best) { $best = $ratio; $bestOld = $capture; $bestFrame = $frame }
        }
    }
    $limit = $sceneTolerance[$Name]
    Write-Host ("[{0}] best match {1:P3} different (limit {2:P1}): {3} vs our frame {4}" -f $Name, $best, $limit, (Split-Path $bestOld -Leaf), $bestFrame)
    if ($best -gt $limit) { throw "${Name}: no capture of the old emulator matches our frames within $limit" }
}

Get-Process gamecom -ErrorAction SilentlyContinue | Stop-Process -Force
foreach ($file in 'GAMECOM.EXE','MAIN.HEX','MAIN0S.HEX','BITMAP2.BIN') {
    $source = Join-Path $OldRoot $file
    if (-not (Test-Path $source)) { $source = Join-Path $OldRoot "Roms\$file" }
    Copy-Item $source (Join-Path $WorkDir $file) -Force
}
$romInOldRoot = Join-Path $OldRoot 'Roms\gamecom.ini'
if (Test-Path $romInOldRoot) { Copy-Item $romInOldRoot (Join-Path $WorkDir 'gamecom.ini') -Force }
else { Copy-Item (Join-Path $OldRoot 'gamecom.ini') (Join-Path $WorkDir 'gamecom.ini') -Force }
(Get-Content (Join-Path $WorkDir 'gamecom.ini')) -replace 'F12PCX=.*','F12PCX=Single' |
    Set-Content (Join-Path $WorkDir 'gamecom.ini') -Encoding ascii
Get-ChildItem (Join-Path $WorkDir 'S*.PCX'), (Join-Path $WorkDir 'cap_*.pcx') -ErrorAction SilentlyContinue | Remove-Item -Force
$oldCart = Join-Path $WorkDir 'cart.bin'
Copy-CartForOld $Rom $oldCart

$scenes = if ($Scene -eq 'all') { @('logo', 'menu', 'game') } else { @($Scene) }
Dump-OurFrames $scenes

$old = Start-Process (Join-Path $WorkDir 'GAMECOM.EXE') -WorkingDirectory $WorkDir -PassThru
try {
    Start-Sleep 3
    $main = Get-OldWindow $old.Id 'Game.Com Emulator*'
    if (-not $main) { throw 'The old main window did not open' }
    Invoke-OldMenu $main 40024  # Window > Open Disasm Window
    Start-Sleep 1
    $disasm = Get-OldWindow $old.Id 'Disassemble*'
    Invoke-OldMenu $disasm 40063  # File > Load Kernel > Full Kernel
    Start-Sleep 2
    Invoke-OldMenu $disasm 40041  # File > Load BIN File
    Start-Sleep 2
    Set-FileNameAndAccept (Get-OldWindow $old.Id 'Open') $oldCart
    Start-Sleep 2
    $addressDialog = Get-OldWindow $old.Id 'Input'
    [void][RefWin]::SetText([RefWin]::GetDlgItem($addressDialog, 1068), 0x000C, [IntPtr]::Zero, '40000')
    [void][RefWin]::SendMessage([RefWin]::GetDlgItem($addressDialog, 1), 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero)
    Start-Sleep 2

    Press-OldKey $disasm 0x73  # F4 powers on; the old accelerator needs this window active
    Start-Sleep 1
    $r = Get-Rect $disasm
    [void][RefWin]::SetForegroundWindow($disasm)
    Click-Old ($r.Left + 147) ($r.Top + 80)  # RUN

    # F12 writes the picture to S<n>.PCX. A 100-pixel-wide one is the powered-off screen and is ignored.
    $script:captureIndex = 0
    function Capture-Series([int]$Count) {
        $list = @()
        for ($i = 0; $i -lt $Count; ++$i) {
            Start-Sleep $CaptureInterval
            Press-OldKey $main 0x7B
            Start-Sleep 1
            $pcx = Get-ChildItem (Join-Path $WorkDir 'S*.PCX') | Sort-Object LastWriteTime -Descending | Select-Object -First 1
            if (-not $pcx) { continue }
            $copy = Join-Path $WorkDir ('cap_{0:D3}.pcx' -f $script:captureIndex++)
            Copy-Item $pcx.FullName $copy -Force
            if ((Get-PcxWidth $copy) -eq 200) { $list += $copy }
        }
        return $list
    }
    $captures = Capture-Series $CaptureCount
    if (-not $captures) { throw 'The old emulator never left the powered-off screen' }
    Write-Host "$($captures.Count) pictures from the old emulator"
    foreach ($name in ($scenes | Where-Object { $_ -ne 'game' })) { Compare-Scene $name $captures }

    if ($scenes -contains 'game') {
        # Touch the BIOS menu's Cartridge icon at the 1x1 size, where the picture is exactly the 200x160 screen.
        Invoke-OldMenu $main 40027
        Start-Sleep 2
        $origin = New-Object RefWin+POINT
        [void][RefWin]::ClientToScreen($main, [ref]$origin)
        [void][RefWin]::SetForegroundWindow($main)
        [void][RefWin]::SetCursorPos($origin.X + 40, $origin.Y + 40)
        Start-Sleep -Milliseconds 300
        [RefWin]::mouse_event(2, 0, 0, 0, [UIntPtr]::Zero)
        Start-Sleep -Milliseconds 1500
        [RefWin]::mouse_event(4, 0, 0, 0, [UIntPtr]::Zero)
        $gameCaptures = Capture-Series $CaptureCount
        Compare-Scene 'game' $gameCaptures
    }
    Write-Host "Reference comparison passed. Captures are in $WorkDir"} finally {
    if (-not $KeepOldRunning -and -not $old.HasExited) { Stop-Process -Id $old.Id -Force }
}