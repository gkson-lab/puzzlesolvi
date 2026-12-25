# puts a puzzle page lookalike on the real screen, runs the real exe against it in three modes, and checks what it says and leaves behind
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
New-Item -ItemType Directory -Force out | Out-Null
$show = Start-Process powershell -PassThru -ArgumentList '-NoProfile', '-Command', @"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
`$f = New-Object Windows.Forms.Form; `$f.FormBorderStyle = 'None'; `$f.AutoScaleMode = 'None'; `$f.StartPosition = 'Manual'; `$f.Location = '0,0'; `$f.Size = '1024,768'; `$f.TopMost = `$true
`$f.BackgroundImage = [Drawing.Image]::FromFile('$PWD\Windows\test\screen.png'); `$f.BackgroundImageLayout = 'None'; `$f.ShowDialog()
"@
Start-Sleep 7
$b = New-Object Drawing.Bitmap 1024, 768; [Drawing.Graphics]::FromImage($b).CopyFromScreen(0, 0, 0, 0, $b.Size); $b.Save("$PWD\out\screen.png")
$said = @{}
foreach ($t in @('best', 0, 0), @('blunder', 6, 0), @('puzzle', 0, 1)) {
  $f = "$PWD\out\$($t[0]).png"; $app = Start-Process .\puzzlesolvi.exe -PassThru -ArgumentList '--picture', $f, $t[1], $t[2]
  if (-not $app.WaitForExit(25000)) { $app.Kill(); Write-Output "$($t[0]) timed out" }
  $said[$t[0]] = if (Test-Path "$f.txt") { (Get-Content "$f.txt") -join ' / ' } else { 'nothing' }; Write-Output "$($t[0]) said: $($said[$t[0]])"
}
# a longer run: memory and disk must stay flat
$app = Start-Process .\puzzlesolvi.exe -PassThru; Start-Sleep 8; $app.Refresh(); $m1 = $app.WorkingSet64; Start-Sleep 12; $app.Refresh(); $m2 = $app.WorkingSet64; $cpu = $app.CPU; $app.Kill(); $show.Kill()
$left = Get-ChildItem "$env:LOCALAPPDATA\puzzlesolvi" -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum
Write-Output "memory $([int]($m1/1MB)) then $([int]($m2/1MB)) mb, cpu $([int]$cpu)s of 20, files kept $($left.Count), $([int]$left.Sum) bytes"
if ($said.best -notmatch 'Qb8\+ brilliant .*overlay 1') { throw 'wrong best move' }
if ($said.blunder -notmatch ' (blunder|miss) at .*overlay 1') { throw 'wrong blunder' }
if ($said.puzzle -notmatch 'Qb8\+ brilliant .*goal \[mate in 2\].*pv \[Qb8\+ Nxb8 Rd8#\]') { throw 'puzzle text not read' }
if ($left.Sum -gt 300000) { throw 'leaves too much on disk' }
if ($m2 - $m1 -gt 30MB) { throw 'memory grows' }
