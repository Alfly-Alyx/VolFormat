# Shows what Microsoft Defender says about defrag.com, scanned as a file and
# while it is copied to the system directory and started. Only for a disposable
# machine.
param($File, $Setup)
$sys = "$env:SystemRoot\System32"
$mp = (Get-ChildItem "$env:ProgramData\Microsoft\Windows Defender\Platform\*\MpCmdRun.exe" -ErrorAction SilentlyContinue | Sort-Object FullName | Select-Object -Last 1).FullName
if (!$mp) { $mp = "$env:ProgramFiles\Windows Defender\MpCmdRun.exe" }
foreach ($f in $File, $Setup) { "SHA-256 $((Get-FileHash $f).Hash) $f" }
Set-Service WinDefend -StartupType Automatic -ErrorAction SilentlyContinue; Start-Service WinDefend -ErrorAction SilentlyContinue
# the runners exclude their drives
$p = Get-MpPreference
"exclusions before: $($p.ExclusionPath)"
if ($p.ExclusionPath) { Remove-MpPreference -ExclusionPath $p.ExclusionPath }
Set-MpPreference -DisableRealtimeMonitoring $false -DisableBehaviorMonitoring $false -DisableIOAVProtection $false -DisableBlockAtFirstSeen $false -MAPSReporting Advanced -SubmitSamplesConsent NeverSend -PUAProtection Enabled -CloudBlockLevel High
& $mp -SignatureUpdate | Select-Object -Last 2
Start-Sleep 20
Get-MpComputerStatus | Format-List AMServiceEnabled, AntivirusEnabled, RealTimeProtectionEnabled, BehaviorMonitorEnabled, AMEngineVersion, AntivirusSignatureVersion, AntivirusSignatureLastUpdated
$p = Get-MpPreference; "exclusions now: $($p.ExclusionPath); cloud: $($p.MAPSReporting), level $($p.CloudBlockLevel)"
& $mp -ValidateMapsConnection | Select-Object -Last 2

"--- control: the EICAR test file must be found"
$dir = "$env:SystemDrive\av"; mkdir $dir | Out-Null
$eicar = 'X5O!P%@AP[4\PZX54(P^)7CC)7}$' + 'EICAR-STANDARD-ANTIVIRUS-TEST-FILE!$H+H*'
try { [IO.File]::WriteAllText("$dir\eicar.com", $eicar) } catch { "write: $_" }
& $mp -Scan -ScanType 3 -File "$dir\eicar.com" -DisableRemediation | Select-Object -Last 8; "exit $LASTEXITCODE"

"--- scan of defrag.com"
& $mp -Scan -ScanType 3 -File $File -DisableRemediation; "exit $LASTEXITCODE (0 = nothing found, 2 = found)"

"--- scan of the installation program"
& $mp -Scan -ScanType 3 -File $Setup -DisableRemediation; "exit $LASTEXITCODE"

"--- real-time protection: copy, start, wait"
Copy-Item $Setup "$dir\setup.exe"
"setup $((Start-Process "$dir\setup.exe" '/S /DEFRAG=1' -Wait -PassThru).ExitCode)"
Copy-Item $File "$dir\defrag.com"
foreach ($i in 1..3) { cmd /c "defrag C: /A" | Select-Object -Last 2; "exit $LASTEXITCODE" }
Start-Sleep 60
"still there: $(Test-Path $sys\defrag.com) $(Test-Path $dir\defrag.com) $(Test-Path $dir\setup.exe)"
& $mp -Scan -ScanType 3 -File "$sys\defrag.com" -DisableRemediation; "exit $LASTEXITCODE"
"--- everything that Defender has found"
Get-MpThreatDetection | ForEach-Object { "$($_.ThreatID) $($_.Resources)" }
Get-MpThreat | ForEach-Object { $_.ThreatName }
exit 0
