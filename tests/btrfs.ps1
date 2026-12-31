# Tests Btrfs with the driver WinBtrfs, on virtual disks.
# Only for a disposable machine: installs the driver, needs administrator rights.
#
# btrfs.ps1 -Setup VolFormat-setup.exe -Driver directory -Disks directory -Out directory -Part 1
#
# Part 1 formats, part 2 checks and trims. The disks are from btrfs-disks.sh, and
# btrfs-verify.sh looks on Linux at what is left in the last directory.
param($Setup, $Driver, $Disks, $Out, $Part)
# the functions of windows.ps1
$t = Get-Content $PSScriptRoot\windows.ps1 -Raw
. ([scriptblock]::Create($t.Substring($t.IndexOf('Add-Type -AssemblyName'), $t.IndexOf('"--- installation"') - $t.IndexOf('Add-Type -AssemblyName'))))
Add-Type -Name D -Namespace N -MemberDefinition @"
[DllImport("kernel32.dll", CharSet=CharSet.Unicode)] public static extern uint QueryDosDeviceW(string n, System.Text.StringBuilder t, uint c);
[DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr CreateFileW(string n, uint a, uint s, IntPtr p, uint c, uint f, IntPtr t);
[DllImport("kernel32.dll", SetLastError=true)] public static extern bool DeviceIoControl(IntPtr h, uint c, byte[] i, int il, byte[] o, int ol, out int n, IntPtr p);
[DllImport("kernel32.dll", SetLastError=true)] public static extern bool SetFilePointerEx(IntPtr h, long d, IntPtr n, uint m);
[DllImport("kernel32.dll", SetLastError=true)] public static extern bool ReadFile(IntPtr h, byte[] b, int l, out int n, IntPtr o);
[DllImport("kernel32.dll", SetLastError=true)] public static extern bool WriteFile(IntPtr h, byte[] b, int l, out int n, IntPtr o);
[DllImport("kernel32.dll")] public static extern bool CloseHandle(IntPtr h);
[DllImport("ntdll.dll")] public static extern int NtFsControlFile(IntPtr h, IntPtr e, IntPtr a, IntPtr c, IntPtr[] s, uint code, IntPtr i, int il, byte[] o, int ol);
"@
function device($l) { $s = New-Object Text.StringBuilder 512; [void][N.D]::QueryDosDeviceW("${l}:", $s, 512); $s.ToString() }
# btrfs, or the name that Windows tells
function filesystem($l) {
    $h = [N.D]::CreateFileW("${l}:\", 0x80, 7, [IntPtr]::Zero, 3, 0x02000000, [IntPtr]::Zero); $n = 0
    $b = [N.D]::NtFsControlFile($h, 0, 0, 0, (New-Object IntPtr[] 2), 0x2220E2, 0, 0, (New-Object byte[] 16), 16) -ge 0; [void][N.D]::CloseHandle($h)
    if ($b) { 'btrfs' } else { try { (New-Object IO.DriveInfo $l).DriveFormat } catch { 'none' } }
}
function label($l) { try { (New-Object IO.DriveInfo $l).VolumeLabel } catch { 'none' } }
function letters { (65..90 | % { $l = [char]$_; $d = device $l; if ($d) { "$l=$d" } }) -join ' ' }
function holds($what, $l) {
    "     write files on $l"; Start-Sleep 4
    $d = New-Object byte[] 20000000; (New-Object Random 1).NextBytes($d)
    try { [IO.File]::WriteAllBytes("${l}:\a long file name.bin", $d); mkdir "${l}:\folder" -EA 0 | Out-Null; 'text' | Set-Content "${l}:\folder\é.txt"
        $r = [Linq.Enumerable]::SequenceEqual([byte[]][IO.File]::ReadAllBytes("${l}:\a long file name.bin"), $d) } catch { $r = "$_" }
    check "$what data" $r True
}
function tool($name, [string[]]$a) { "     start $name $a"; Start-Sleep 5; $o = ('N' | & $name @a 2>&1) -join ' '; $script:code = $LASTEXITCODE; "     $name $a -> $code : $($o -replace '\s+', ' ')" }
function attach($file) { "     attach $file"; Start-Sleep 5; dp "select vdisk file=$file" "attach vdisk"; Start-Sleep 5 }
function find-btrfs { foreach ($c in 65..90) { $l = [string][char]$c; if ((device $l) -like '\Device\Btrfs{*') { return $l } } }
$ErrorActionPreference = 'Continue'
$w = (Get-Location).Path; $sys = "$env:SystemRoot\System32"
"$([Environment]::OSVersion.Version)"

"--- setup"
check "setup" (Start-Process $Setup '/S' -Wait -PassThru).ExitCode 0
make "$w\one.vhdx" 3000 mbr X
start-app X:
check "no Btrfs without the driver" (@(items $idFs) -contains 'Btrfs') False
close-app
"--- a Btrfs volume without the driver"
foreach ($f in 'NTFS', 'exFAT', 'FAT32', 'UDF') {
    Copy-Item "$Disks\good.vhd" "$w\old-$f.vhd"; attach "$w\old-$f.vhd"
    # the same disk as before for Windows, so it can get the letter again a moment later
    $l = @{ NTFS = 'W'; exFAT = 'V'; FAT32 = 'U'; UDF = 'T' }[$f]; Start-Sleep 3
    $p = Get-DiskImage "$w\old-$f.vhd" | Get-Disk | Get-Partition | select -First 1; "type $($p.MbrType) letter $($p.DriveLetter)"
    if ($p.DriveLetter -match '[A-Z]') { $l = [string]$p.DriveLetter } else { $p | Set-Partition -NewDriveLetter $l }
    start-app "${l}:"; check "$f over Btrfs, no driver" (run $f 0 OLD) '*Format complete.'; close-app; Start-Sleep 2; check "$f" (filesystem $l) $f; drop "$w\old-$f.vhd"
}

"--- driver"
Get-ChildItem $Driver -Recurse -Include btrfs.sys, btrfs.cat | % { $s = Get-AuthenticodeSignature $_.FullName; "$($_.FullName): $($s.Status) $($s.SignerCertificate.Subject) / $($s.SignerCertificate.Issuer) $($s.SignerCertificate.NotAfter)" }
$inf = (Get-ChildItem $Driver -Recurse -Filter btrfs.inf | select -First 1).FullName
Get-ChildItem $Driver -Recurse -Filter btrfs.cat | select -First 1 | % { $c = (Get-AuthenticodeSignature $_.FullName).SignerCertificate; if ($c) { $s = New-Object Security.Cryptography.X509Certificates.X509Store 'TrustedPublisher', 'LocalMachine'; $s.Open('ReadWrite'); $s.Add($c); $s.Close() } }
'     pnputil'; Start-Sleep 5; pnputil /add-driver $inf /install; "pnputil $LASTEXITCODE"
sc.exe query btrfs
if (!(Test-Path $sys\ubtrfs.dll)) {
    $p = Start-Process rundll32.exe "setupapi.dll,InstallHinfSection DefaultInstall 132 $inf" -PassThru; [void]$p.WaitForExit(60000); "rundll32 $($p.ExitCode)"
}
Get-ChildItem $sys\ubtrfs.dll, $sys\mkbtrfs.exe, $sys\drivers\btrfs.sys -EA 0 | % { "$_ $($_.VersionInfo.FileVersion)" }
start-app X:
"list with the state of the service '$((Get-Service btrfs -EA 0).Status)': $((items $idFs) -join ' ')"
close-app
'     start the driver'; Start-Sleep 5; sc.exe start btrfs; Start-Sleep 5; sc.exe query btrfs
Get-WinEvent -FilterHashtable @{ LogName = 'System'; StartTime = (Get-Date).AddMinutes(-5) } -EA 0 | ? Message -match 'btrfs' | select -First 5 | % { $_.Message }
if ((Get-Service btrfs -EA 0).Status -ne 'Running') { "FAIL the driver is not running"; exit 1 }

"--- what WinBtrfs does itself"
"before: $(letters)"
tool format.com X:, /FS:Btrfs, /V:OWN, /Q, /Y
Start-Sleep 5; "after format.com: $(letters)"
$l = find-btrfs; "letter $l, file system $(filesystem $l), label $(label $l)"
if ($l) { holds "format.com" $l; tool chkdsk "${l}:"; tool "$sys\defrag.exe" "${l}:"
    New-Item HKLM:\SOFTWARE\VolFormat\Checkers\Test -Force | Out-Null
    Set-ItemProperty HKLM:\SOFTWARE\VolFormat\Checkers\Test Library "$sys\ubtrfs.dll"; Set-ItemProperty HKLM:\SOFTWARE\VolFormat\Checkers\Test Signatures '65600:5F42485266535F4D'
    tool chkdsk "${l}:"; "its own ChkdskEx, called by chkdsk: exit code {0:X}" -f $code
    Remove-Item HKLM:\SOFTWARE\VolFormat\Checkers\Test }
drop "$w\one.vhdx"; Remove-Item "$w\one.vhdx"

foreach ($f in 'NTFS', 'exFAT', 'FAT32', 'UDF') { attach "$w\old-$f.vhd"; check "not Btrfs any more, $f" "$(find-btrfs)" ''; "letters: $(letters)"; drop "$w\old-$f.vhd"; Remove-Item "$w\old-$f.vhd" }
if ($Part -ne 2) {
"--- format"
make "$w\two.vhdx" 6000 mbr X
"letters: $(letters)"
start-app X:
check "Btrfs in the list" (@(items $idFs) -contains 'Btrfs') True
check "tooltip" (tip Btrfs) '*WinBtrfs*'
check "bad label" (run Btrfs 0 'a/b') '*characters that this file system*'
check "Btrfs" (run Btrfs 0 'Été 2026') '*Format complete.'
"letters: $(letters)"
shot done
check "file system" (filesystem X) btrfs; check "label" (label X) 'Été 2026'; holds "Btrfs" X
close-app; start-app X:
check "selected drive" (current $idDrive) 'X:*'
check "current file system" (current $idFs) Btrfs
check "description" ([UI]::Text([UI]::GetDlgItem((main), 1008))) '*Btrfs, Été 2026'
foreach ($f in 'Btrfs', 'NTFS', 'FAT32') { check "mounted, $f" (run $f 0 A) '*The driver WinBtrfs is using this volume*' }
check "still there" (label X) 'Été 2026'; holds "after that" X
close-app; drop "$w\two.vhdx"; Start-Sleep 2; attach "$w\two.vhdx"
"letters after the disk was removed and attached: $(letters)"; check "label" (label (find-btrfs)) 'Été 2026'
drop "$w\two.vhdx"; Remove-Item "$w\two.vhdx"
foreach ($f in 'NTFS', 'exFAT', 'FAT32') {
    make "$w\$f.vhdx" 3000 gpt X; start-app X:
    check "$f" (run $f 0 OLD) '*Format complete.'; Start-Sleep 2; holds $f X
    check "Btrfs over $f" (run Btrfs 0 NEW) '*Format complete.'
    "letters: $(letters)"; check "file system" (filesystem X) btrfs; check "label" (label X) NEW; holds "Btrfs over $f" X
    close-app; drop "$w\$f.vhdx"; Remove-Item "$w\$f.vhdx"
}

"--- full format, small volumes, a second partition"
make "$w\small.vhdx" 100 mbr X; start-app X:
check "too small" (run Btrfs 0 X) '*too small for this file system*'
close-app; drop "$w\small.vhdx"; Remove-Item "$w\small.vhdx"
make "$w\small.vhdx" 131 mbr X; start-app X:
check "128 MB" (run Btrfs 0 SMALL) '*Format complete.'; holds "128 MB" X
close-app; drop "$w\small.vhdx"; Remove-Item "$w\small.vhdx"
dp "create vdisk file=$w\both.vhdx maximum=2000 type=expandable" "select vdisk file=$w\both.vhdx" "attach vdisk" "convert gpt" "create partition primary size=900" "format fs=ntfs label=NEXT quick" "assign letter=Y" "create partition primary" "assign letter=X"; Start-Sleep 3
holds "next partition" Y; $sum = (Get-FileHash 'Y:\a long file name.bin').Hash
start-app X:
check "all sectors, over an unknown volume" (run Btrfs 0 FULL @(6) 0) '*Format complete.'
"letters: $(letters)"; check "file system" (filesystem X) btrfs; holds "full" X
close-app
dp "select volume Y" "remove letter=Y"; drop "$w\both.vhdx"; attach "$w\both.vhdx"
"letters: $(letters)"; $y = 65..90 | % { [string][char]$_ } | ? { (Test-Path "${_}:\") -and (label $_) -eq 'NEXT' }
if (!$y) { Get-Partition -DiskNumber (Get-DiskImage "$w\both.vhdx").Number | ? { (Get-Volume -Partition $_ -EA 0).FileSystemLabel -eq 'NEXT' } | Set-Partition -NewDriveLetter Y; $y = 'Y' }
check "next partition unchanged" (Get-FileHash "${y}:\a long file name.bin").Hash $sum
drop "$w\both.vhdx"; Remove-Item "$w\both.vhdx"

"--- without a drive letter"
make "$w\linux.vhdx" 1000 gpt X; $dev = device X
$p = Get-Partition -DriveLetter X
dp "select vdisk file=$w\linux.vhdx" "select partition $($p.PartitionNumber)" "remove letter=X" "set id=0FC63DAF-8483-4772-8E79-3D69D8477DE4 override"
start-app $dev
check "file systems" ((items $idFs) -join ' ') 'FAT32 Btrfs'
check "Btrfs" (run Btrfs 0 LINUX) '*Format complete.'; close-app; Start-Sleep 4
"letters: $(letters)"; Update-Disk $p.DiskNumber
check "partition type unchanged" (Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber).GptType '{0fc63daf-8483-4772-8e79-3d69d8477de4}'
$l = find-btrfs; if ($l) { check "label" (label $l) LINUX; holds "without a letter" $l }
drop "$w\linux.vhdx"; Remove-Item "$w\linux.vhdx"

}
if ($Part -ne 1) {
"--- chkdsk"
Copy-Item $Disks\*.vhd $Out
foreach ($n in 'good', 'one', 'both') {
    attach "$Out\$n.vhd"; $l = find-btrfs; "$n is $l"
    tool chkdsk "${l}:"; check "$n, without /F" $code 3
    tool chkdsk "${l}:", /F; check "$n, /F" $code @{ good = 0; one = 1; both = 3 }[$n]
    tool chkdsk "${l}:", /F; check "$n, /F again" $code @{ good = 0; one = 0; both = 3 }[$n]
    drop "$Out\$n.vhd"; Start-Sleep 2
}

"--- defrag"
make "$w\trim.vhdx" 6000 gpt X; $part = device X
start-app X:; check "Btrfs" (run Btrfs 0 TRIM) '*Format complete.'; close-app; holds "before trim" X
# a mark in the space that is not used, behind the volume
$h = [N.D]::CreateFileW("\\.\GLOBALROOT$part", [uint32]3221225472, 3, [IntPtr]::Zero, 3, 0, [IntPtr]::Zero); "open $part $h"
$n = 0; $b = New-Object byte[] 67108864; (New-Object Random 2).NextBytes($b); $pos = [long]4500MB; $c = New-Object byte[] 67108864
"seek $([N.D]::SetFilePointerEx($h, $pos, [IntPtr]::Zero, 0)) write $([N.D]::WriteFile($h, $b, $b.Length, [ref]$n, [IntPtr]::Zero)) $n error $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
function zeros { [void][N.D]::SetFilePointerEx($h, $pos, [IntPtr]::Zero, 0); $n = 0; $ok = [N.D]::ReadFile($h, $c, $c.Length, [ref]$n, [IntPtr]::Zero); $z = 0; for ($i = 0; $i -lt $c.Length; $i += 4096) { if ($c[$i] -eq 0 -and $c[$i + 1] -eq 0) { $z++ } }; "read $ok $n, $z of $($c.Length / 4096) blocks are zero" }
zeros
foreach ($a in '/A', '/D', '/X') { tool defrag.com X:, $a; check "defrag $a" $code 1 }
tool defrag.com X:, /L; check "defrag /L" $code 0; zeros
tool defrag.com X:; check "defrag" $code 0
$m = New-Object Threading.Mutex $true, "Global\VolFormatOptimize-Disk$((Get-DiskImage "$w\trim.vhdx").Number)"
tool defrag.com X:, /L; check "another one is running" $code 1; $m.ReleaseMutex()
[void][N.D]::CloseHandle($h); holds "after trim" X
drop "$w\trim.vhdx"; Remove-Item "$w\trim.vhdx"
make "$Out\format.vhd" 400 mbr X fixed
start-app X:; check "Btrfs" (run Btrfs 0 TEST) '*Format complete.'; close-app; holds "for Linux" X
tool defrag.com X:, /L; drop "$Out\format.vhd"

}
"failed: $script:bad"
exit $script:bad
