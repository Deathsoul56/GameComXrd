param(
    [Parameter(Mandatory=$true)][string]$Rtl,
    [Parameter(Mandatory=$true)][string]$Fast,
    [int]$Context = 3,
    [switch]$Timing
)
# Compares two instruction traces (the RTL's and the native machine's). State (pc, opcode, PS, SP, R0-R15) must match
# on every line; with -Timing the per-instruction durations are compared too and summarised per opcode.
$r = Get-Content $Rtl
$f = Get-Content $Fast
$base = [uint64](($r[0] -split ' ')[0])
$n = [Math]::Min($r.Count, $f.Count)
$timingMismatch = @{}
function Strip($line) { $p = ($line -split ' ', 2)[1] -split ' '; ($p[0..20] -join ' ') }
function Beat($line) { [uint64](($line -split ' ')[0]) }
for ($i = 0; $i -lt $n; $i++) {
    if ((Strip $r[$i]) -ne (Strip $f[$i])) {
        "First state difference at instruction $i of $n"
        for ($k = [Math]::Max(0, $i - $Context); $k -lt [Math]::Min($n, $i + 2); $k++) {
            "{0}{1,6} rtl : {2}" -f ($(if ($k -eq $i) {'>'} else {' '}), $k, $r[$k])
            "{0}{1,6} fast: {2}" -f ($(if ($k -eq $i) {'>'} else {' '}), $k, $f[$k])
        }
        exit 1
    }
    if ($Timing -and $i + 1 -lt $n) {
        $rd = (Beat $r[$i + 1]) - (Beat $r[$i])
        $fd = (Beat $f[$i + 1]) - (Beat $f[$i])
        if ($rd -ne $fd) {
            $op = ((Strip $r[$i]) -split ' ')[1]
            $next = ($f[$i] -split ' ')[-1]
            $nb = [Convert]::ToInt32($next, 16)
            $desc = "{0:X2}/{1}" -f ($nb -band 0xC0), $(if (($nb -band 7) -eq 0) {'z'} else {'r'})
            $key = "$op desc=$desc rtl=$rd fast=$fd"
            if (-not $timingMismatch.ContainsKey($key)) { $timingMismatch[$key] = @{count = 0; first = $i} }
            $timingMismatch[$key].count++
        }
    }
}
"State identical for $n instructions"
if ($Timing) {
    if ($timingMismatch.Count -eq 0) { "Timing identical" }
    else {
        "Timing differences (opcode, RTL beats, native beats):"
        $timingMismatch.GetEnumerator() | Sort-Object { $_.Value.count } -Descending | ForEach-Object { "  {0}  x{1} (first at {2})" -f $_.Key, $_.Value.count, $_.Value.first }
    }
}
