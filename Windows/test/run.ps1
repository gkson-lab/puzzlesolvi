# puts a chess site lookalike on the real screen, runs the real exe against it, and checks what it says and what it leaves behind
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
New-Item -ItemType Directory -Force out | Out-Null
$show = Start-Process powershell -PassThru -ArgumentList '-NoProfile', '-Command', @"
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
`$f = New-Object Windows.Forms.Form; `$f.FormBorderStyle = 'None'; `$f.AutoScaleMode = 'None'; `$f.StartPosition = 'Manual'; `$f.Location = '0,0'; `$f.Size = '1024,768'
`$f.BackgroundImage = [Drawing.Image]::FromFile('$PWD\Windows\test\screen.png'); `$f.BackgroundImageLayout = 'None'; `$f.ShowDialog()
"@
Start-Sleep 4
$b = New-Object Drawing.Bitmap 1024, 768; [Drawing.Graphics]::FromImage($b).CopyFromScreen(0, 0, 0, 0, $b.Size); $b.Save("$PWD\out\screen.png")
$app = Start-Process .\puzzlesolvi.exe -PassThru -ArgumentList '--picture', "$PWD\out\window.png"
if (-not $app.WaitForExit(25000)) { $app.Kill(); Write-Output 'timed out' }
$said = if (Test-Path out\window.png.txt) { Get-Content out\window.png.txt } else { 'nothing' }; Write-Output "said: $said"
# a second run, left going for 20 seconds: memory and disk must stay flat
$app = Start-Process .\puzzlesolvi.exe -PassThru; Start-Sleep 8; $app.Refresh(); $m1 = $app.WorkingSet64; Start-Sleep 12; $app.Refresh(); $m2 = $app.WorkingSet64; $cpu = $app.CPU; $app.Kill(); $show.Kill()
$left = Get-ChildItem "$env:LOCALAPPDATA\puzzlesolvi" -Recurse -File -ErrorAction SilentlyContinue | Measure-Object Length -Sum
Write-Output "memory $([int]($m1/1MB)) then $([int]($m2/1MB)) mb, cpu $([int]$cpu)s of 20, files kept $($left.Count), $([int]$left.Sum) bytes"
if ($said -notmatch 'Qb8\+ brilliant') { throw 'wrong move' }
if ($said -notmatch 'overlay 1') { throw 'no arrow' }
if ($left.Sum -gt 300000) { throw 'leaves too much on disk' }
if ($m2 - $m1 -gt 30MB) { throw 'memory grows' }
