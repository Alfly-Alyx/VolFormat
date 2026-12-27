# Tests uraw.dll with the real chkdsk of Windows, on virtual disks. A stand-in
# takes the place of the drivers, it only prints its arguments.
# Only for a disposable machine: puts uraw.dll into the system directory.
#
# chkdsk.ps1 -Build build\Release -Tools directory with uraw_test.exe and checker.dll
param($Build, $Tools)

$script:bad = 0
function check($what, $got, $want) {
    if ("$got" -like $want) { "OK   $what = $got" } else { "FAIL $what = $got, expected $want"; $script:bad++ }
}
function dp { $args | Set-Content dp.txt; $o = diskpart /s dp.txt; if ($LASTEXITCODE) { "diskpart: $o"; $script:bad++ } }
$test = "$Tools\uraw_test.exe"
$key = 'HKLM:\SOFTWARE\VolFormat\Checkers'
function add($name, $dll, $signatures) {
    New-Item "$key\$name" -Force | Out-Null
    Set-ItemProperty "$key\$name" Library $dll; Set-ItemProperty "$key\$name" Signatures $signatures
}
function clear-keys { if (Test-Path $key) { Remove-Item $key -Recurse } }
function put($position, $bytes) { $o = & $test write \\.\X: $position $bytes; if ($LASTEXITCODE) { "FAIL write: $o"; $script:bad++ } }
# runs chkdsk X:, the volume must stay the same because the stand-in never writes
function run($what, $code, $text, [string[]]$options = @(), $exe = "$env:SystemRoot\System32\chkdsk.exe") {
    $before = & $test sum \\.\X:
    $o = ('N' | & $exe X: @options 2>&1) -join ' '; $rc = $LASTEXITCODE
    "     $o"
    check "$what, output" ($o -replace '\s+', ' ') "*$text*"
    check "$what, exit code" $rc $code
    check "$what, unchanged" (& $test sum \\.\X:) $before
    if ($text -notlike '*CHECKER*') { check "$what, no driver called" ($o -like '*CHECKER *fix=*') False }
}

$w = (Get-Location).Path
$dir = "$env:ProgramFiles\checkers"; mkdir $dir | Out-Null
Copy-Item "$Tools\checker.dll" "$dir\one.dll"; Copy-Item "$Tools\checker.dll" "$dir\two.dll"
Copy-Item "$Build\x86\samplefs.dll" "$dir\x86.dll"
check "Windows has no uraw.dll" (Test-Path $env:SystemRoot\System32\uraw.dll) False

dp "create vdisk file=$w\raw.vhdx maximum=200 type=expandable" "select vdisk file=$w\raw.vhdx" "attach vdisk" "convert mbr" "create partition primary" "assign letter=X"
Start-Sleep 3
put 0 58465342
run "without uraw.dll" 3 "RAW"

Copy-Item "$Build\x64\uraw.dll" $env:SystemRoot\System32

run "nothing registered" 3 "No installed driver"
add one "$dir\one.dll" '0:58465342'
$env:CHECKER_RESULT = '1'; $env:CHECKER_STATUS = '0'; $env:CHECKER_ERROR = '0'
run "no option" 0 "CHECKER one.dll fix=0 *open=0 "
run "/f" 0 "CHECKER one.dll fix=1 *open=0 " /f
run "/x" 0 "CHECKER one.dll fix=1 flags=0x1?? *open=0 " /x
run "/r" 0 "CHECKER one.dll fix=1 *open=0 " /r
run "/v" 0 "CHECKER one.dll fix=0 *open=0 " /v
foreach ($s in 1, 2, 3) { $env:CHECKER_STATUS = "$s"; run "status $s" $s "CHECKER one.dll" /f }
$env:CHECKER_RESULT = '0'; $env:CHECKER_ERROR = '5'
run "driver fails" 3 "CHECKER one.dll" /f
$env:CHECKER_RESULT = '1'; $env:CHECKER_STATUS = '0'; $env:CHECKER_ERROR = '0'
run "/spotfix" 0 "CHECKER one.dll fix=1 flags=0x4000 *open=0 " /spotfix
run "32-bit chkdsk" 3 "RAW" @() "$env:SystemRoot\SysWOW64\chkdsk.exe"

put 65588 526549734572324673
add two "$dir\two.dll" '65588:526549734572324673'
run "two file systems, /f" 3 "looks like" /f
add two "$dir\one.dll" '65588:526549734572324673'
run "two names of one driver" 0 "CHECKER one.dll"
Remove-Item "$key\two"
add one one.dll '0:58465342';               run "relative path" 3 "not valid" /f
add one "$dir\none.dll" '0:58465342';       run "missing library" 3 "could not be loaded" /f
add one "$dir\x86.dll" '0:58465342';        run "library for x86" 3 "another type of processor" /f
add one "$dir\one.dll" '0:58465342 x';      run "mistake in the signatures" 3 "No installed driver" /f
add one "$dir\one.dll" '1080:53EF+1100:00000000'
put 0 4C554B53BABE; put 1080 53EF;          run "LUKS" 3 "belongs to LUKS" /f
dp "select vdisk file=$w\raw.vhdx" "detach vdisk"

"--- file systems of Windows, with a signature that fits all of them"
add one "$dir\one.dll" '510:55AA+65532!FFFFFFFF'
dp "create vdisk file=$w\own.vhdx maximum=1000 type=expandable" "select vdisk file=$w\own.vhdx" "attach vdisk" "convert mbr" "create partition primary" "assign letter=X"
Start-Sleep 3
foreach ($fs in 'NTFS', 'FAT32', 'exFAT') {
    Format-Volume -DriveLetter X -FileSystem $fs -Force | Out-Null
    foreach ($option in '', '/f') {
        [string[]]$a = @($option | ? { $_ })
        $o = ('N' | chkdsk X: @a 2>&1) -join ' '; $rc = $LASTEXITCODE
        check "$fs $option, exit code" $rc 0
        check "$fs $option, own chkdsk" ($o -like "*$fs*" -and $o -notlike '*CHECKER*' -and $o -notlike '*belongs to*') True
    }
}
dp "select vdisk file=$w\own.vhdx" "detach vdisk"
clear-keys

"failed: $script:bad"
exit $script:bad
