# Tests defrag.com with the real defrag of Windows, on virtual disks. A
# stand-in takes the place of the program of a driver.
# Only for a disposable machine: puts defrag.com into the system directory.
#
# defrag.ps1 -Build build\Release\x64 -Tools directory with optimizer.exe,
#            uraw_test.exe and defrag_test.com, which starts optimizer.exe
#            in place of defrag.exe
param($Build, $Tools)

$script:bad = 0
function check($what, $got, $want) {
    if ("$got" -ceq "$want") { "OK   $what" } else { "FAIL $what = $got, expected $want"; $script:bad++ }
}
# diskpart can return an error although it says that the disk is detached
function dp { $args | Set-Content dp.txt; $o = diskpart /s dp.txt; if ($LASTEXITCODE -and "$o" -notlike '*successfully detached*') { "diskpart: $o"; $script:bad++ } }
# nothing changes the command line here
function start-raw($file, $line, $in) {
    $i = [Diagnostics.ProcessStartInfo]::new($file, $line)
    $i.UseShellExecute = $false; $i.RedirectStandardOutput = $true; $i.RedirectStandardError = $true; $i.RedirectStandardInput = $true
    if ($file -like "$Tools*") { $i.StandardOutputEncoding = [Text.Encoding]::UTF8 }
    $p = [Diagnostics.Process]::Start($i)
    if ($in) { $p.StandardInput.WriteLine($in) }; $p.StandardInput.Close()
    $e = $p.StandardError.ReadToEndAsync(); $o = $p.StandardOutput.ReadToEnd(); $p.WaitForExit()
    [pscustomobject]@{ out = $o; err = $e.Result; rc = $p.ExitCode }
}
$sys = "$env:SystemRoot\System32"
$test = "$Tools\uraw_test.exe"
$key = 'HKLM:\SOFTWARE\VolFormat\Checkers'
function add($name, $signatures, $values) {
    if (Test-Path "$key\$name") { Remove-Item "$key\$name" }
    New-Item "$key\$name" -Force | Out-Null
    Set-ItemProperty "$key\$name" Signatures $signatures
    foreach ($v in $values.Keys) { Set-ItemProperty "$key\$name" $v $values[$v] }
}
function put($position, $bytes) { $o = & $test write \\.\X: $position $bytes; if ($LASTEXITCODE) { "FAIL write: $o"; $script:bad++ } }

$w = (Get-Location).Path
dp "create vdisk file=$w\ntfs.vhdx maximum=600 type=expandable" "select vdisk file=$w\ntfs.vhdx" "attach vdisk" "convert mbr" "create partition primary" "format fs=ntfs quick" "assign letter=T"
dp "create vdisk file=$w\raw.vhdx maximum=200 type=expandable" "select vdisk file=$w\raw.vhdx" "attach vdisk" "convert mbr" "create partition primary" "assign letter=X"
Start-Sleep 3
$b = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes("$sys\defrag.exe"))
"defrag.exe has a manifest: $($b.Contains('<assembly')), level: $([regex]::Match($b, 'requestedExecutionLevel[^>]*').Value -replace '\s+', ' ')"

"--- the command line for defrag.exe"
$env:OPTIMIZER_EXIT = '0x89000001'
foreach ($line in '', ' ', '/?', 'C:', 'C: /O', '  C:   /A  /V ', '/C /H /O /$', '"C:\" /A', '"C:\a b\\" "x""y" \"z', '/E C: X: /D', 'T: /M 2 /I 5', 'C: %1 ^& | é', 'Q: /O', 'X: /Z', 'X:') {
    $r = start-raw "$Tools\defrag_test.com" $line
    $rest = if ($line) { " $line" } else { '' }
    check "[$line]" $r.out.Trim() "OPTIMIZER [defrag$rest]".Trim()
    check "[$line], stderr" $r.err.Trim() 'to stderr'
    check "[$line], exit code" ('{0:x}' -f $r.rc) '89000001'
}
$env:OPTIMIZER_INPUT = '1'
check "standard input" ((start-raw "$Tools\defrag_test.com" 'C:' 'hello').out -like '*hello*') True
$env:OPTIMIZER_INPUT = $null; $env:OPTIMIZER_EXIT = $null

"--- the real defrag.exe"
Copy-Item "$Build\defrag.com" $sys
check "cmd finds" ((cmd /c "where defrag")[0]) "$sys\defrag.com"
check "PowerShell finds" ((Get-Command defrag).Source -eq "$sys\defrag.com") True
# the progress is shown a different number of times
function numbers($s) { ($s -replace '\d+([.,]\d+)?', '#' -replace '\s+', ' ' -replace '[\w ]+: #% complete\.+', '' -replace '\s+', ' ') }
foreach ($line in 'T: /A', 'T: /A /V', 'T: /O', 'T:', 'T: /D /H', 'T: /L', '/E T: X: /A', 'T: X: /A', 'X: /A', 'X:', 'Q: /O', '/?', 'T: /Z', '', 'T: /A /D') {
    foreach ($shell in 'cmd', 'powershell') {
        if ($shell -eq 'cmd') { $a = "/d /c defrag.exe $line"; $b = "/d /c defrag $line" }
        else { $a = "-NoProfile -Command `"defrag.exe $line; exit `$LASTEXITCODE`""; $b = "-NoProfile -Command `"defrag $line; exit `$LASTEXITCODE`"" }
        # the same defrag.exe does not always print the same, so ask it more than once
        $e1 = start-raw $shell $a; $e2 = start-raw $shell $a; $y = start-raw $shell $b; $z = start-raw $shell $b; $e3 = start-raw $shell $a
        $x = $e1, $e2, $e3
        if (($x | % { numbers $_.out } | Select-Object -Unique).Count -gt 1) { "     defrag.exe $line prints different things, lengths $($x | % { (numbers $_.out).Length }), defrag.com: $((numbers $y.out).Length) $((numbers $z.out).Length)" }
        foreach ($c in $y, $z) {
            check "$shell, defrag $line, output is one of defrag.exe" (($x | % { numbers $_.out }) -ccontains (numbers $c.out)) True
            check "$shell, defrag $line, stderr" (numbers $c.err) (numbers $e1.err)
            check "$shell, defrag $line, exit code $($e1.rc)" $c.rc $e1.rc
        }
    }
}
"     $(numbers (start-raw cmd '/d /c defrag X: /A').out)"

"--- volumes of drivers"
$exe = "$env:ProgramFiles\an optimizer\one.exe"
mkdir (Split-Path $exe) | Out-Null; Copy-Item "$Tools\optimizer.exe" $exe
$all = @{ OptimizeProgram = $exe; OptimizeArguments = '%1'; OptimizeAnalyze = 'analyse %1 /x "%1"'; OptimizeTrim = 'no drive' }
# result of defrag.com: which program got what
function run($what, $line, $rc, $text, $file = "$sys\defrag.com") {
    $before = & $test sum \\.\X:
    $r = start-raw $file $line
    $o = "$($r.out) $($r.err)" -replace '\s+', ' '
    if ($o -like "*$text*") { "OK   $what" } else { "FAIL ${what}: $o"; $script:bad++ }
    if ($null -ne $rc) { check "$what, exit code" $r.rc $rc }
    check "$what, driver called" ($o -like '*OPTIMIZER `["*') ($text.Contains('`["'))
    check "$what, unchanged" (& $test sum \\.\X:) $before
}
$fake = "$Tools\defrag_test.com"
put 0 58465342
add xfs '0:58465342' $all
$env:OPTIMIZER_EXIT = '5'
run 'X:' 'X:' 5 "OPTIMIZER ``[`"$exe`" X:] to stderr"
run 'x:\ /o' 'x:\ /o' 5 "OPTIMIZER ``[`"$exe`" X:]"
run '/A /V /H' 'X: /A /V /H' 5 "OPTIMIZER ``[`"$exe`" analyse X: /x `"X:`"]"
$guid = (Get-CimInstance Win32_Volume -Filter "DriveLetter='X:'").DeviceID
run 'volume name' "$guid /A" 5 "OPTIMIZER ``[`"$exe`" analyse X:"
run '/Analyze' 'X: /analyze /Verbose /NormalPriority /MaxRuntime 5' 5 "OPTIMIZER ``[`"$exe`" analyse X:"
$env:OPTIMIZER_EXIT = $null
run '/Defrag' 'X: /Defrag' 1 'option /D is not available'
run '/BootOptimize' 'X: /BootOptimize' 1 'not available'
run '/OnlyPreferred' 'X: /O /OnlyPreferred' 0 'OPTIMIZER `[defrag X: /O /OnlyPreferred]' $fake
run '/D, no value' 'X: /D' 1 'option /D is not available'
run '/L, without %1' 'X: /L' 1 'option /L is not available'
$env:TEST_FRENCH = '1'
run 'in French' 'X: /D' 1 "L'option /D n'est pas disponible" $fake
$env:TEST_FRENCH = $null
run '/X' 'X: /X' 1 'not available'
run '/A /D' 'X: /A /D' 1 'not available'
run 'with a disk of Windows' 'T: X: /A' 0 'OPTIMIZER `[defrag T: X: /A]*command of its own' $fake
run '/C' '/C /O' 0 'OPTIMIZER `[defrag /C /O]' $fake
run '/E' '/E X: /O' 0 'OPTIMIZER `[defrag /E X: /O]' $fake
run 'unknown option' 'X: /Y' 0 'OPTIMIZER `[defrag X: /Y]' $fake
run 'NTFS' 'T: /O' 0 'OPTIMIZER `[defrag T: /O]' $fake
$o = & $exe break "$sys\defrag.com" X: 2>&1
check "Ctrl+Break, exit code" $LASTEXITCODE 7; check "Ctrl+Break, waits" ("$o" -like '*stopped*') True

add xfs '0:58465342' @{ OptimizeProgram = 'one.exe'; OptimizeArguments = '%1' };          run 'relative path' 'X:' 1 'not valid'
add xfs '0:58465342' @{ OptimizeProgram = "$exe.bat"; OptimizeArguments = '%1' };         run 'no .exe' 'X:' 1 'not valid'
add xfs '0:58465342' @{ OptimizeProgram = 'C:\none.exe'; OptimizeArguments = '%1' };      run 'missing program' 'X:' 1 'could not be started'
add xfs '0:58465342' @{ Library = 'C:\none.dll' };                                        run 'only chkdsk' 'X:' 1 "can't optimize"
add xfs '0:58465342 x' $all;                                                              run 'mistake in the signatures' 'X:' 0 'OPTIMIZER `[defrag X:]' $fake
add xfs '0:58465342' $all
put 65588 526549734572324673
add reiser '65588:526549734572324673' @{ Library = 'C:\none.dll' };                       run 'two file systems' 'X:' 1 'looks like'
Remove-Item "$key\reiser"
add xfs '1080:53EF+1100:00000000' $all
put 0 4C554B53BABE; put 1080 53EF;                                                        run 'LUKS' 'X:' 0 'OPTIMIZER `[defrag X:]' $fake
dp "select vdisk file=$w\raw.vhdx" "detach vdisk"

"--- file systems of Windows, with a signature that fits all of them"
add all '510:55AA+65532!FFFFFFFF' $all
dp "create vdisk file=$w\own.vhdx maximum=2000 type=expandable" "select vdisk file=$w\own.vhdx" "attach vdisk" "convert mbr" "create partition primary" "assign letter=X"
Start-Sleep 3
foreach ($fs in 'NTFS', 'FAT32', 'exFAT', 'FAT', 'ReFS') {
    # not all versions of Windows create a small ReFS
    if ($fs -eq 'FAT') { cmd /c "echo Y| format X: /fs:FAT /q /x /v:x >nul 2>&1" } else { Format-Volume -DriveLetter X -FileSystem $fs -Force -ErrorAction SilentlyContinue | Out-Null }
    $is = (Get-Volume X).FileSystemType
    if ("$is" -ne $fs) { "SKIP $fs, the volume has $is"; continue }
    run $fs 'X: /O' 0 'OPTIMIZER `[defrag X: /O]' $fake
}
dp "select vdisk file=$w\own.vhdx" "detach vdisk"
dp "select vdisk file=$w\ntfs.vhdx" "detach vdisk"
Remove-Item $key -Recurse
Remove-Item "$sys\defrag.com"
check "defrag.exe is what is left" ((Get-Command defrag).Source -eq "$sys\defrag.exe") True

"failed: $script:bad"
exit $script:bad
