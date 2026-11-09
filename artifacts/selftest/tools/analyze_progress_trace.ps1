# Analyze a FUSION_PROGRESS_TRACE dump: range / 0.5s samples / peak-trough timing.
param(
    [Parameter(Mandatory = $true)][string]$TracePath,
    [Parameter(Mandatory = $true)][string]$Label
)
$ErrorActionPreference = 'Stop'
$rows = @()
foreach ($line in Get-Content -LiteralPath $TracePath) {
    if ($line -match 'progress t=(\d+)ms value=([0-9.]+) running=(\d)') {
        $rows += [pscustomobject]@{ t = [int]$Matches[1]; v = [double]$Matches[2]; r = [int]$Matches[3] }
    }
}
if ($rows.Count -eq 0) { throw "no progress samples in $TracePath" }
$min = ($rows | Measure-Object v -Minimum).Minimum
$max = ($rows | Measure-Object v -Maximum).Maximum

"trace: $Label"
"window: {0}ms  samples={1}  valueMin={2:F4}  valueMax={3:F4}  runningValues={4}" -f `
    $rows[-1].t, $rows.Count, $min, $max, (($rows | Select-Object -ExpandProperty r -Unique) -join ',')
""
"sample every 500ms (first frame at/after each mark):"
"  t(ms)   value   running"
for ($mark = 0; $mark -le $rows[-1].t; $mark += 500) {
    $row = $rows | Where-Object { $_.t -ge $mark } | Select-Object -First 1
    if ($null -eq $row) { break }
    "  {0,5}   {1:F4}   {2}" -f $row.t, $row.v, $row.r
}
""

# Downward crossings into the bottom of the triangle, upward crossings into the top.
$troughs = @()
$peaks = @()
for ($i = 1; $i -lt $rows.Count; $i++) {
    $prev = $rows[$i - 1]; $cur = $rows[$i]
    if ($prev.v -ge 0.01 -and $cur.v -lt 0.01) { $troughs += $cur.t }
    if ($prev.v -le 0.99 -and $cur.v -gt 0.99) { $peaks += $cur.t }
}
"trough crossings (value < 0.01): " + (($troughs | ForEach-Object { "${_}ms" }) -join ', ')
"peak crossings   (value > 0.99): " + (($peaks | ForEach-Object { "${_}ms" }) -join ', ')
$periods = @()
for ($i = 1; $i -lt $peaks.Count; $i++) { $periods += ($peaks[$i] - $peaks[$i - 1]) }
for ($i = 1; $i -lt $troughs.Count; $i++) { $periods += ($troughs[$i] - $troughs[$i - 1]) }
if ($periods.Count -gt 0) {
    "period between consecutive peaks/troughs: " + (($periods | ForEach-Object { "${_}ms" }) -join ', ')
} else {
    "period: (not enough cycles in window)"
}
