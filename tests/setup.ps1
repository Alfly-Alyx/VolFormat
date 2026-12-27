# Tests how the installation program treats uraw.dll in the system directory.
# Only for a disposable machine.
#
# setup.ps1 -Setup VolFormat-setup.exe -Other any.dll -Ext uext.dll
param($Setup, $Other, $Ext)

$script:bad = 0
function check($what, $got, $want) {
    if ("$got" -like $want) { "OK   $what = $got" } else { "FAIL $what = $got, expected $want"; $script:bad++ }
}
$sys = "$env:SystemRoot\System32"; $uraw = "$sys\uraw.dll"
$uninstall = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\VolFormat'
$key = 'HKLM:\SOFTWARE\VolFormat\Checkers'
function hash($f) { if (Test-Path $f) { (Get-FileHash $f).Hash } else { 'none' } }
function install { (Start-Process $Setup /S -Wait -PassThru).ExitCode }
function remove { Start-Process "$env:ProgramFiles\VolFormat\Uninstall.exe" /S -Wait; Start-Sleep 5 }
function leftovers { @(Get-ChildItem $sys -Filter 'ns*.tmp').Count + @(Get-ChildItem $sys -Filter 'uraw.new').Count }
$old = leftovers

"--- nothing there"
check "no uraw.dll" (hash $uraw) none
check "setup" (install) 0
$ours = hash $uraw
check "uraw.dll" ("$((Get-Item $uraw).VersionInfo.ProductName) $((Get-Item $uraw).VersionInfo.InternalName)") 'VolFormat uraw'
check "nothing for the 32-bit chkdsk" (Test-Path "$env:SystemRoot\SysWOW64\uraw.dll") False
check "again" (install) 0
check "uraw.dll" (hash $uraw) $ours
check "no files left" (leftovers) $old

"--- in use"
$h = [Runtime.InteropServices.NativeLibrary]::Load($uraw)
check "setup" (install) 0
check "uraw.dll" (hash $uraw) $ours
remove
check "removed" (hash $uraw) none
$p = (Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' -ErrorAction SilentlyContinue).PendingFileRenameOperations
check "deleted at the next start" (@($p) -like "*\System32\ns*.tmp").Count 1
[Runtime.InteropServices.NativeLibrary]::Free($h)
Get-ChildItem $sys -Filter 'ns*.tmp' | Remove-Item

"--- uraw.dll of another program"
Copy-Item $Other $uraw; $foreign = hash $uraw
check "setup" (install) 0
check "uraw.dll" (hash $uraw) $foreign
remove
check "after removal" (hash $uraw) $foreign
Remove-Item $uraw

"--- uraw.dll of Ext4Fsd"
Copy-Item $Ext "$sys\uext4.dll"; Copy-Item $Ext $uraw; $ext4 = hash $uraw
check "setup, not registered" (install) 0
check "uraw.dll" (hash $uraw) $ext4
New-Item "$key\ext" -Force | Out-Null
Set-ItemProperty "$key\ext" Library "$sys\uext4.dll"; Set-ItemProperty "$key\ext" Signatures '1080:53EF+1100:00000000'
check "setup, registered" (install) 0
check "uraw.dll" (hash $uraw) $ours
check "setup again" (install) 0
remove
check "given back" (hash $uraw) $ext4
check "key of the driver" (Test-Path "$key\ext") True
check "setup" (install) 0
Remove-Item "$sys\uext4.dll"
remove
check "Ext4Fsd is gone" (hash $uraw) none
Remove-Item $key -Recurse

"--- older version"
check "setup" (install) 0
Set-ItemProperty $uninstall DisplayVersion 9.10
Remove-Item $uraw
check "setup" (install) 0
check "nothing changed" (hash $uraw) none
check "version" (Get-ItemProperty $uninstall).DisplayVersion 9.10
remove
check "removed" (Test-Path $uninstall) False
check "no files left" (leftovers) $old

"failed: $script:bad"
exit $script:bad
