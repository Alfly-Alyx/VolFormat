# Tests uraw.dll with the real chkdsk and the library of Ext4Fsd, on virtual
# disks with an ext volume. Only for a disposable machine.
#
# chkdsk-ext.ps1 -Build build\Release -Tools directory with uraw_test.exe -Ext directory with uext.dll, e2fsck.exe and disks
param($Build, $Tools, $Ext)

$script:bad = 0
function check($what, $got, $want) {
    if ("$got" -like $want) { "OK   $what = $got" } else { "FAIL $what = $got, expected $want"; $script:bad++ }
}
function dp { $args | Set-Content dp.txt; $o = diskpart /s dp.txt; if ($LASTEXITCODE) { "diskpart: $o" } }
function attach($n) {
    dp "select vdisk file=$Ext\disks\$n.vhd" "attach vdisk"; Start-Sleep 3
    dp "select vdisk file=$Ext\disks\$n.vhd" "select partition 1" "assign letter=X"; Start-Sleep 2
}
function detach($n) { dp "select vdisk file=$Ext\disks\$n.vhd" "detach vdisk"; Start-Sleep 1 }
function sum { & "$Tools\uraw_test.exe" sum \\.\X: }
function run($what, $code, [string[]]$options = @()) {
    $before = sum
    $o = ('N' | chkdsk X: @options 2>&1) -join "`n"; $rc = $LASTEXITCODE
    $o
    check "$what, exit code" $rc $code
    if (-not $options) { check "$what, unchanged" (sum) $before }
}

$sys = "$env:SystemRoot\System32"
Copy-Item "$Build\x64\uraw.dll" $sys -Force
Copy-Item "$Ext\uext.dll" "$sys\uext4.dll"; Copy-Item "$Ext\e2fsck.exe" $sys
$key = 'HKLM:\SOFTWARE\VolFormat\Checkers\ext'
New-Item $key -Force | Out-Null
Set-ItemProperty $key Library '%SystemRoot%\System32\uext4.dll' -Type ExpandString
Set-ItemProperty $key Signatures '1080:53EF+1100:00000000 1080:53EF+1100:01000000'

attach good; run "healthy volume" 0; detach good
attach bad
run "damaged volume" 3
run "damaged volume, /f" 1 /f
run "repaired volume" 0
detach bad
attach xfs; run "XFS without a driver" 3 /f; detach xfs

"failed: $script:bad"
exit $script:bad
