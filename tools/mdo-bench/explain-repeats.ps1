# SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Lists every run of repeated ticks in an mdo-bench deck-mode trace and what the visible deck and the loads were doing.
# usage: powershell -File explain-repeats.ps1 -Dir records\traces\smoke -Mode deck
param([Parameter(Mandatory)][string]$Dir, [string]$Mode = 'deck')
$ticks = Import-Csv "$Dir\ticks-$Mode.csv"
$t0 = [int64]$ticks[0].woke_ns
$frames = @{ '0' = Import-Csv "$Dir\frames-$Mode-A.csv" }
if (Test-Path "$Dir\frames-$Mode-B.csv") { $frames['1'] = Import-Csv "$Dir\frames-$Mode-B.csv" }
$loads = @()
foreach ($n in 'A', 'B') { if (Test-Path "$Dir\loads-$Mode-$n.csv") { $loads += Import-Csv "$Dir\loads-$Mode-$n.csv" } }
$start = $null; $n = 0; $prevDeck = $null
foreach ($r in $ticks) {
  if ($r.fresh -eq '0') { if ($null -eq $start) { $start = $r }; $n++ }
  else {
    if ($n -ge 1) {
      $ms = ([int64]$start.woke_ns - $t0) / 1e6
      $f = $frames[$start.deck] | ? { [double]$_.video_time_ms -ge $ms - 50 -and [double]$_.video_time_ms -le $ms + 17 * $n }
      $slow = ($f | ? { [double]$_.render_ms -ge 15 } | Measure).Count
      $unpub = ($f | ? { $_.published -eq '0' } | Measure).Count
      $near = $loads | ? { ([int64]$_.start_ns - $t0) / 1e6 -lt $ms + 17 * $n -and ([int64]$_.end_ns - $t0) / 1e6 -gt $ms - 400 } | % { "tok$($_.token)@$([int](([int64]$_.start_ns-$t0)/1e6))-$([int](([int64]$_.end_ns-$t0)/1e6))ms" }
      '{0,6} len={1,2} deck={2} t={3,6}ms frames={4} slow>=15ms={5} unpublished={6} loads_near=[{7}]' -f $start.tick, $n, $start.deck, [int]$ms, ($f | Measure).Count, $slow, $unpub, ($near -join ' ')
    }
    $start = $null; $n = 0
  }
}
