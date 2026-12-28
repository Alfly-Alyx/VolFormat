# Tests how the installation program treats uraw.dll and defrag.com in the system
# directory.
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
function install($options = '') { (Start-Process $Setup "/S $options" -Wait -PassThru).ExitCode }
function remove { Start-Process "$env:ProgramFiles\VolFormat\Uninstall.exe" /S -Wait; Start-Sleep 5 }
function leftovers { @(Get-ChildItem $sys -Filter 'ns*.tmp').Count + @(Get-ChildItem $sys -Filter '*.new').Count }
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

"--- can't be written"
check "setup" (install) 0
$lock = [IO.File]::Open($uraw, 'Open', 'Read', 'Read')
check "setup" (install) 3
$lock.Close()
check "uraw.dll" (hash $uraw) $ours
check "no files left" (leftovers) $old
remove

"--- uraw.dll of another program"
Copy-Item $Other $uraw; $foreign = hash $uraw
check "setup" (install) 0
check "uraw.dll" (hash $uraw) $foreign
remove
check "after removal" (hash $uraw) $foreign
Remove-Item $uraw

"--- Ext4Fsd first"
# PowerShell takes the / in the name for a separator
function library { [Microsoft.Win32.Registry]::GetValue('HKEY_LOCAL_MACHINE\SOFTWARE\VolFormat\Checkers\ext2/ext3/ext4', 'Library', 'none') }
Copy-Item $Ext "$sys\uext4.dll"; Copy-Item $Ext $uraw; Copy-Item $Other "$sys\e2fsck.exe"; $ext4 = hash $uraw
check "setup" (install) 0
check "uraw.dll" (hash $uraw) $ours
check "key" (library) "$sys\uext4.dll"
check "setup again" (install) 0
remove
check "given back" (hash $uraw) $ext4
check "key is kept" (library) "$sys\uext4.dll"
Remove-Item $uraw, "$sys\uext4.dll", "$sys\e2fsck.exe"

"--- VolFormat first"
[Microsoft.Win32.Registry]::LocalMachine.DeleteSubKeyTree('SOFTWARE\VolFormat\Checkers')
check "setup" (install) 0
check "no key" ("$(library)" -in '', 'none') True
Copy-Item $Ext "$sys\uext4.dll"; Copy-Item $Other "$sys\e2fsck.exe"
check "setup again" (install) 0
check "key" (library) "$sys\uext4.dll"
Remove-Item "$sys\uext4.dll", "$sys\e2fsck.exe"
remove
check "Ext4Fsd is gone" (hash $uraw) none
check "key is gone" ("$(library)" -in '', 'none') True

"--- other values are kept, the driver is removed first"
function ext-key($sub = 'Checkers\ext2/ext3/ext4') { [Microsoft.Win32.Registry]::LocalMachine.CreateSubKey("SOFTWARE\VolFormat\$sub") }
function names($sub = 'Checkers\ext2/ext3/ext4') {
    $k = [Microsoft.Win32.Registry]::LocalMachine.OpenSubKey("SOFTWARE\VolFormat\$sub")
    if ($k) { ($k.GetValueNames() | sort) -join ' '; $k.Close() } else { 'no key' }
}
foreach ($c in @('OptimizeProgram', 'OptimizeProgram Signatures'), @('Other', 'Other'), @('', '')) {
    Copy-Item $Ext "$sys\uext4.dll"; Copy-Item $Other "$sys\e2fsck.exe"
    check "setup" (install) 0
    check "values" (names) 'Library Signatures'
    $k = ext-key; $k.SetValue($c[0], 'C:\x.exe'); $k.Close()
    Remove-Item "$sys\uext4.dll", "$sys\e2fsck.exe"
    remove
    check "value '$($c[0])' is kept" "'$(names)'" "'$($c[1])'"
    [Microsoft.Win32.Registry]::LocalMachine.DeleteSubKeyTree('SOFTWARE\VolFormat')
}
check "setup" (install) 0
foreach ($n in 'FileSystems', 'Checkers', '') { $k = ext-key $n; $k.SetValue('Other', 'x'); $k.Close() }
remove
foreach ($n in 'FileSystems', 'Checkers', '') { check "value in '$n' is kept" (names $n) Other }
[Microsoft.Win32.Registry]::LocalMachine.DeleteSubKeyTree('SOFTWARE\VolFormat')
check "setup" (install) 0
foreach ($n in 'FileSystems', 'Checkers') { (ext-key $n).Close() }
remove
check "empty keys are deleted" (names '') 'no key'

"--- key of the driver itself"
New-Item "$key\ext" -Force | Out-Null; Set-ItemProperty "$key\ext" Library "$sys\uext4.dll"
Copy-Item $Ext "$sys\uext4.dll"; Copy-Item $Other "$sys\e2fsck.exe"
check "setup" (install) 0
check "no second key" ("$(library)" -in '', 'none') True
Remove-Item "$sys\uext4.dll", "$sys\e2fsck.exe"
remove
check "key of the driver is kept" (Test-Path "$key\ext") True
Remove-Item $key -Recurse

"--- defrag.com"
$defrag = "$sys\defrag.com"; $exe = hash "$sys\defrag.exe"
check "setup" (install) 0
check "not without being asked" (hash $defrag) none
check "setup with it" (install '/DEFRAG=1') 0
$com = hash $defrag
check "defrag.com" ("$((Get-Item $defrag).VersionInfo.ProductName) $((Get-Item $defrag).VersionInfo.InternalName)") 'VolFormat defrag'
check "version" (Get-Item $defrag).VersionInfo.ProductVersion (Get-ItemProperty $uninstall).DisplayVersion
check "nothing for 32-bit programs" (Test-Path "$env:SystemRoot\SysWOW64\defrag.com") False
check "update without the option" (install) 0
check "is kept" (hash $defrag) $com
check "setup that removes it" (install '/DEFRAG=0') 0
check "removed" (hash $defrag) none
check "uraw.dll stays" (hash $uraw) $ours
check "setup with it" (install '/DEFRAG=1') 0
$p = Start-Process $defrag 'C: /A /V' -PassThru -WindowStyle Hidden
check "setup, in use or just finished" (install) 0
$p.WaitForExit()
check "defrag.com" (hash $defrag) $com
$lock = [IO.File]::Open($defrag, 'Open', 'Read', 'Read')
check "setup, can't be written" (install) 3
check "setup, can't be removed" (install '/DEFRAG=0') 3
$lock.Close()
check "defrag.com" (hash $defrag) $com
remove
check "removed with VolFormat" (hash $defrag) none
Copy-Item $Other $defrag
foreach ($o in '', '/DEFRAG=1', '/DEFRAG=0') { check "defrag.com of another program, setup $o" (install $o) 0; check "defrag.com" (hash $defrag) $foreign }
remove
check "after removal" (hash $defrag) $foreign
Remove-Item $defrag
check "defrag.exe of Windows" (hash "$sys\defrag.exe") $exe
Get-ChildItem $sys -Filter 'ns*.tmp' | Remove-Item -ErrorAction SilentlyContinue
$old = leftovers

"--- update of the published 1.0.1"
$first = "$pwd\VolFormat-1.0.1.exe"
Invoke-WebRequest https://github.com/Alfly-Alyx/VolFormat/releases/download/v1.0.1/VolFormat-setup.exe -OutFile $first
check "file" (hash $first) f04a837def155709ca5b3a8fea1d11fdeef5083f2708d68b9289eea0871e141d
check "setup of 1.0.1" (Start-Process $first /S -Wait -PassThru).ExitCode 0
check "version" (Get-ItemProperty $uninstall).DisplayVersion 1.0.1
check "setup" (install) 0
$new = (Get-ItemProperty $uninstall).DisplayVersion
check "newer version" ([version]$new -gt [version]'1.0.1') True
check "version of VolFormat.exe" (Get-Item "$env:ProgramFiles\VolFormat\VolFormat.exe").VersionInfo.ProductVersion $new
check "version of uraw.dll" (Get-Item $uraw).VersionInfo.ProductVersion $new
remove
check "removed" (Test-Path $uninstall) False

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
