# one sitting: the app stays open while the screen goes from puzzle to puzzle, to a blank page, to a game. every board must be found again
$show = Start-Process powershell -PassThru -ArgumentList '-NoProfile', '-Command', @"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
`$f = New-Object Windows.Forms.Form; `$f.FormBorderStyle = 'None'; `$f.AutoScaleMode = 'None'; `$f.StartPosition = 'Manual'; `$f.Location = '0,0'; `$f.Size = '1024,768'; `$f.TopMost = `$true; `$f.BackgroundImageLayout = 'None'
`$script:i = -1; `$t = New-Object Windows.Forms.Timer; `$t.Interval = 100
`$t.Add_Tick({ `$t.Interval = 5000; `$script:i++; if (`$script:i -gt 6) { `$f.Close() } else { `$f.BackgroundImage = [Drawing.Image]::FromFile("$PWD\sit\`$(`$script:i).png"); Add-Content '$PWD\shown.txt' ([Environment]::TickCount.ToString() + ' ' + `$script:i) } }); `$t.Start(); `$f.ShowDialog()
"@
$app = Start-Process .\puzzlesolvi.exe -PassThru -ArgumentList '--log', "$PWD\log.txt", 1
Start-Sleep 48; if (-not $show.HasExited) { $show.Kill() }; $app.Kill()
$want = Get-Content sit\want.txt; $shown = @(Get-Content shown.txt | ForEach-Object { [long]($_ -split ' ')[0] }); $log = Get-Content log.txt; $bad = 0
for ($i = 0; $i -lt $want.Count; $i++) {
  if ($want[$i] -eq '-') { continue }
  $end = if ($i + 1 -lt $shown.Count) { $shown[$i + 1] } else { [long]::MaxValue }
  $hit = $log | Where-Object { $p = $_ -split ' '; [long]$p[0] -ge $shown[$i] -and [long]$p[0] -lt $end -and $p[1] -eq $want[$i] } | Select-Object -Last 1
  if ($hit) { Write-Output "sat $i said: $([long]($hit -split ' ')[0] - $shown[$i]) ms, $hit" } else { $bad++; Write-Output "sat $i said: nothing for $($want[$i])" }
}
if ($bad) { $log; throw "lost the board $bad times" }
