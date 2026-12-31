# Tests the installed VolFormat on virtual disks, by using its window.
# Only for a disposable machine: needs administrator rights and diskpart.
#
# windows.ps1 -Setup VolFormat-setup.exe -Sample samplefs.dll -Ext uext.dll -Out directory
#             [-AllTypes: more types of partitions, 15 minutes longer]
param($Setup, $Sample, $Ext, $Out, [switch]$AllTypes)

Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type @"
using System; using System.Text; using System.Collections.Generic; using System.Runtime.InteropServices;
public class UI {
  delegate bool EnumProc(IntPtr h, IntPtr p);
  [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc f, IntPtr p);
  [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
  [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr h, int id);
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
  [DllImport("user32.dll")] public static extern bool IsWindowEnabled(IntPtr h);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, string l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, StringBuilder l);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern IntPtr SendMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, int[] r);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint f, int x, int y, int d, IntPtr e);
  [DllImport("user32.dll", CharSet=CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
  public static IntPtr Find(int pid, string name) {
    foreach (var h in Windows(pid)) { var s = new StringBuilder(99); GetClassNameW(h, s, 99); if (s.ToString() == name) return h; }
    return IntPtr.Zero;
  }
  public static IntPtr[] Windows(int pid) {
    var a = new List<IntPtr>();
    EnumWindows((h, p) => { uint q; GetWindowThreadProcessId(h, out q); if (q == pid && IsWindowVisible(h)) a.Add(h); return true; }, IntPtr.Zero);
    return a.ToArray();
  }
  public static string Text(IntPtr h) { var s = new StringBuilder(1024); SendMessageW(h, 0x0D, (IntPtr)1024, s); return s.ToString(); }
  public static string Item(IntPtr h, int i) { var s = new StringBuilder(1024); SendMessageW(h, 0x148, (IntPtr)i, s); return s.ToString(); }
}
"@

$script:bad = 0
function check($what, $got, $want) {
    if ("$got" -like $want) { "OK   $what = $got" } else { "FAIL $what = $got, expected $want"; $script:bad++ }
}
function dp { $args | Set-Content dp.txt; $o = diskpart /s dp.txt; if ($LASTEXITCODE) { "diskpart: $o" } }

$idDrive = 1001; $idFs = 1002; $idBlock = 1003; $idLabel = 1004; $idQuick = 1005; $idLog = 1007
$exe = "$env:ProgramFiles\VolFormat\VolFormat.exe"

function start-app($a) {
    $script:app = if ($a) { Start-Process $exe $a -PassThru } else { Start-Process $exe -PassThru }
    wait-window
}
function wait-window {
    for ($i = 0; $i -lt 100; $i++) { Start-Sleep -Milliseconds 100; if ([UI]::Windows($app.Id).Count) { return } }
    "FAIL no window"; $script:bad++
}
function main { [UI]::Windows($app.Id) | ? { [UI]::GetDlgItem($_, $idDrive) -ne 0 } | select -First 1 }
function box { [UI]::Windows($app.Id) | ? { [UI]::GetDlgItem($_, $idDrive) -eq 0 } | select -First 1 }
function box-text($b) { [UI]::Text([UI]::GetDlgItem($b, 0xFFFF)) -replace '\s+', ' ' }
function press($w, $id) { [void][UI]::PostMessageW($w, 0x111, [IntPtr]$id, [IntPtr]::Zero) }
function items($id) {
    $c = [UI]::GetDlgItem((main), $id); $n = [int][UI]::SendMessageW($c, 0x146, [IntPtr]0, [IntPtr]0)
    if ($n -gt 0) { 0..($n - 1) | % { [UI]::Item($c, $_) } }
}
function current($id) {
    $c = [UI]::GetDlgItem((main), $id); $n = [int][UI]::SendMessageW($c, 0x147, [IntPtr]0, [IntPtr]0)
    if ($n -ge 0) { [UI]::Item($c, $n) }
}
function pick($id, $text) {
    $w = main; $c = [UI]::GetDlgItem($w, $id)
    # the whole text, FAT is also the start of FAT32
    $n = [int][UI]::SendMessageW($c, 0x158, [IntPtr](-1), $text)
    [void][UI]::SendMessageW($c, 0x14E, [IntPtr]$n, [IntPtr]0)
    if ($n -lt 0) { "FAIL '$text' is not in the list"; $script:bad++ }
    [void][UI]::SendMessageW($w, 0x111, [IntPtr](0x10000 + $id), $c)
}
function shot($name) {
    $r = New-Object int[] 4; [void][UI]::GetWindowRect((main), $r)
    $i = New-Object Drawing.Bitmap ($r[2] - $r[0]), ($r[3] - $r[1])
    [Drawing.Graphics]::FromImage($i).CopyFromScreen($r[0], $r[1], 0, 0, $i.Size)
    $i.Save("$Out\$name.png")
}
# answers the message boxes until the format has ended, returns their text
function wait-done($answers = @(6), $seconds = 300) {
    $n = 0; $idle = 0; $all = @()
    for ($i = 0; $i -lt $seconds * 10; $i++) {
        Start-Sleep -Milliseconds 100
        $b = box
        if ($b) {
            $all += box-text $b
            $id = if ($n -lt $answers.Count) { $answers[$n] } else { 1 }; $n++
            if ($id -eq 1) { $id = 2 }      # a box with only OK takes IDCANCEL
            press $b $id
            for ($j = 0; $j -lt 50 -and (box) -eq $b; $j++) { Start-Sleep -Milliseconds 100 }
        } elseif ($n -and [UI]::IsWindowEnabled([UI]::GetDlgItem((main), 1))) {
            # the last message comes a moment after the button is enabled
            if (++$idle -ge 10) { break }
        } else { $idle = 0 }
    }
    $all -join ' | '
}
function run($fs, $block, $label, $answers = @(6), $quick = 1) {
    pick $idFs $fs
    if ($block) { pick $idBlock "$block bytes" }
    [void][UI]::SendMessageW([UI]::GetDlgItem((main), $idLabel), 0x0C, [IntPtr]0, $label)
    [void][UI]::SendMessageW([UI]::GetDlgItem((main), $idQuick), 0xF1, [IntPtr]$quick, [IntPtr]0)
    press (main) 1
    wait-done $answers
}
# the tooltip of a filesystem in the open list, empty if there is none
function tip($fs) {
    $c = [UI]::GetDlgItem((main), $idFs); $r = New-Object int[] 4
    [void][UI]::SendMessageW($c, 0x14F, [IntPtr]1, [IntPtr]0); Start-Sleep -Milliseconds 500
    $l = [UI]::Find($app.Id, 'ComboLBox'); [void][UI]::GetWindowRect($l, $r)
    $h = [int][UI]::SendMessageW($l, 0x1A1, [IntPtr]0, [IntPtr]0)
    [void][UI]::SetCursorPos($r[0] + 30, $r[1] + $h * [array]::IndexOf(@(items $idFs), $fs) + 6)
    [UI]::mouse_event(1, 1, 1, 0, [IntPtr]0); Start-Sleep 1
    $t = [UI]::Find($app.Id, 'tooltips_class32')
    if ($t -ne 0) { [UI]::Text($t) -replace '\s+', ' ' }
    [void][UI]::SendMessageW($c, 0x14F, [IntPtr]0, [IntPtr]0); Start-Sleep -Milliseconds 200
}
function close-app { press (main) 2; [void]$app.WaitForExit(10000) }
function make($file, $mb, $style, $l, $type = 'expandable') {
    dp "create vdisk file=$file maximum=$mb type=$type" "select vdisk file=$file" "attach vdisk" "convert $style" "create partition primary" "assign letter=$l"
    Start-Sleep 3
}
function drop($file) { dp "select vdisk file=$file" "detach vdisk" }
# the volume must be mounted by Windows, hold a file and pass chkdsk
function use($what, $l, $fs, $label, $cluster) {
    $v = Get-Volume -DriveLetter $l
    check "$what filesystem" $v.FileSystem $fs
    check "$what label" $v.FileSystemLabel $label
    if ($cluster) { check "$what cluster" $v.AllocationUnitSize $cluster }
    $d = New-Object byte[] 5000000; (New-Object Random 1).NextBytes($d)
    [IO.File]::WriteAllBytes("${l}:\a long file name.bin", $d)
    Write-VolumeCache $l
    check "$what data" ([Linq.Enumerable]::SequenceEqual([byte[]][IO.File]::ReadAllBytes("${l}:\a long file name.bin"), $d)) True
    $o = chkdsk "${l}:"; check "$what chkdsk" $LASTEXITCODE 0
    if ($LASTEXITCODE) { $o }
}

"--- installation"
$uninstall = 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\VolFormat'
check "not installed yet" (Test-Path $uninstall) False
check "silent setup" (Start-Process $Setup /S -Wait -PassThru).ExitCode 0
check "installed" (Test-Path $exe) True
check "program name" (Get-Item $exe).VersionInfo.FileDescription VolFormat
check "installed version" (Get-ItemProperty $uninstall).DisplayVersion '1.*'
check "installed location" (Get-ItemProperty $uninstall).InstallLocation (Split-Path $exe)
check "silent setup again" (Start-Process $Setup /S -Wait -PassThru).ExitCode 0
$lock = [IO.File]::Open($exe, 'Open', 'Read', 'Read')
check "silent setup, file in use" (Start-Process $Setup /S -Wait -PassThru).ExitCode 3
$lock.Close()
$key = 'HKLM:\SOFTWARE\VolFormat\FileSystems'
function add($name, $dll, $sizes) {
    New-Item "$key\$name" -Force | Out-Null
    Set-ItemProperty "$key\$name" Library $dll; Set-ItemProperty "$key\$name" BlockSizes $sizes
    Set-ItemProperty "$key\$name" LabelMax 16 -Type DWord
}
add SampleFS $Sample '4096 8192'
Set-ItemProperty "$key\SampleFS" Description 'Text of the driver.'
foreach ($v in 2, 3, 4) { add "ext$v" $Ext '1024 2048 4096' }

$w = (Get-Location).Path
"--- 100 GB, MBR"
make "$w\big.vhdx" 102400 mbr X
$item = (New-Object -ComObject Shell.Application).NameSpace(17).ParseName('X:\')
$verb = $item.Verbs() | ? { $_.Name -like 'Format (more*' }
check "right-click menu" $verb.Name 'Format (more file systems)...'
$verb.DoIt(); Start-Sleep 3
$script:app = Get-Process VolFormat -ErrorAction SilentlyContinue | select -First 1
check "started from the menu" ($null -ne $app) True
check "window title" ([UI]::Text((main))) VolFormat
check "drive from the menu" (current $idDrive) 'X:*'
check "file systems" ((items $idFs) -join ' ') 'NTFS exFAT FAT32 UDF ReFS ext2 ext3 ext4 SampleFS'
check "no system drive" @(@(items $idDrive) -like 'C:*').Count 0
[void][UI]::SetForegroundWindow((main)); Start-Sleep 1; shot window
check "tooltip of FAT32" (tip FAT32) 'Universal format: *4 GB per file.'
check "tooltip of ext4" (tip ext4) '*Linux*16 TB per file*'
check "tooltip of a driver" (tip SampleFS) 'Text of the driver.'
check "tooltip closed" ([UI]::Find($app.Id, 'tooltips_class32')) 0
check "answer no" (run FAT32 0 X @(7)) 'ALL DATA*X: * Msft Virtual Disk Format it as FAT32?'
check "FAT32" (run FAT32 0 'big disk') '*Format complete.'
use FAT32 X FAT32 'BIG DISK' 32768
check "FAT32 size" ([math]::Round((Get-Volume X).Size / 1GB)) 100
check "FAT32 partition type" (Get-Partition -DriveLetter X).MbrType 12
check "bad label" (run FAT32 0 'a/b') '*characters that this file system*'
check "exFAT" (run exFAT 1048576 'Label') '*Format complete.'
use exFAT X exFAT Label 1048576
check "NTFS not aligned" (run NTFS 2097152 X) '*start of the partition*'
check "NTFS" (run NTFS 1048576 'A longer label for NTFS') '*Format complete.'
use NTFS X NTFS 'A longer label for NTFS' 1048576
check "current file system" (current $idFs) NTFS

"--- volume in use"
$h = [IO.File]::Open("X:\open.txt", 'Create', 'ReadWrite', 'ReadWrite')
check "in use, no" (run FAT32 0 A @(6, 7)) '*Dismount and format it anyway?'
check "still NTFS" (Get-Volume X).FileSystem NTFS
check "in use, FAT32" (run FAT32 0 A @(6, 6)) '*anyway? | Format complete.'
try { $h.Close() } catch { }
$h = [IO.File]::Open("X:\open.txt", 'Create', 'ReadWrite', 'ReadWrite')
check "in use, NTFS" (run NTFS 0 B @(6, 6)) '*anyway? | Format complete.'
try { $h.Close() } catch { }
use NTFS X NTFS B 4096

foreach ($f in 'FAT32', 'exFAT') {
    check "$f over NTFS" (run $f 0 ONE) '*Format complete.'
    $h = [IO.File]::Open("X:\open.txt", 'Create', 'ReadWrite', 'ReadWrite')
    check "in use, $f, FAT32" (run FAT32 0 TWO @(6, 6)) '*anyway? | Format complete.'
    try { $h.Close() } catch { }
    use "in use, $f" X FAT32 TWO
    check "NTFS again" (run NTFS 0 B) '*Format complete.'
}

"--- cancel"
foreach ($f in 'FAT32', 'NTFS', 'ReFS') {
    pick $idFs $f; [void][UI]::SendMessageW([UI]::GetDlgItem((main), $idQuick), 0xF1, [IntPtr]0, [IntPtr]0)
    press (main) 1; for ($i = 0; $i -lt 50 -and !(box); $i++) { Start-Sleep -Milliseconds 100 }
    press (box) 6; Start-Sleep 2; if ($f -eq 'FAT32') { shot running }
    check "$f keeps the computer awake" ((powercfg /requests) -match 'VolFormat\.exe').Count 1
    press (main) 2
    for ($i = 0; $i -lt 600; $i++) { Start-Sleep -Milliseconds 100; if ([UI]::IsWindowEnabled([UI]::GetDlgItem((main), 1))) { break } }
    check "cancel $f" ([UI]::Text([UI]::GetDlgItem((main), $idLog))) '*Cancelled. The*'
    check "sleep is possible after $f" ((powercfg /requests) -match 'VolFormat\.exe').Count 0
}
close-app; drop "$w\big.vhdx"; Remove-Item "$w\big.vhdx"

"--- another volume gets the drive letter before the answer"
function wait-box { for ($i = 0; $i -lt 100 -and !(box); $i++) { Start-Sleep -Milliseconds 100 } }
foreach ($f in 'FAT32', 'NTFS', 'SampleFS') { foreach ($how in 'letter moved', 'disk removed') {
    make "$w\one.vhdx" 1000 mbr X; make "$w\two.vhdx" 1000 mbr Y
    dp "select volume X" "format fs=ntfs label=ONE quick" "select volume Y" "format fs=ntfs label=TWO quick"
    start-app X:
    pick $idFs $f; press (main) 1; wait-box
    check "$f, $how, confirmed drive" (box-text (box)) '*NTFS, ONE*'
    if ($how -eq 'disk removed') { drop "$w\one.vhdx" } else { dp "select volume X" "remove letter=X" }
    dp "select volume Y" "remove letter=Y" "assign letter=X"; Start-Sleep 2
    check "$f, $how, other volume" (Get-Volume X).FileSystemLabel TWO
    check "$f, $how" (wait-done @(6)) '*removed or exchanged*'
    check "$f, $how, not formatted" (Get-Volume X).FileSystemLabel TWO
    close-app
    if ($how -ne 'disk removed') { drop "$w\one.vhdx" }
    drop "$w\two.vhdx"; Remove-Item "$w\one.vhdx", "$w\two.vhdx"
} }

"--- the largest FAT32 volume, GPT"
make "$w\max.vhdx" 2097140 gpt X
start-app X:
check "FAT32" (run FAT32 0 MAX) '*Format complete.'
use "FAT32 2 TB" X FAT32 MAX 32768
"size: $((Get-Volume X).Size)"
check "UDF" (run UDF 0 MAX) '*Format complete.'
use "UDF 2 TB" X UDF MAX 512
check "UDF size" ([math]::Round((Get-Volume X).Size / 1GB)) 2048
close-app; drop "$w\max.vhdx"; Remove-Item "$w\max.vhdx"

"--- 20 TB"
make "$w\huge.vhdx" 20971520 gpt X
start-app X:
check "no FAT and UDF" @(@(items $idFs) | ? { $_ -in 'FAT', 'UDF' }).Count 0
check "FAT32 refused" (run FAT32 0 X) '*too large for this file system*'
check "exFAT" (run exFAT 0 HUGE) '*Format complete.'
use "exFAT 20 TB" X exFAT HUGE
check "NTFS" (run NTFS 0 HUGE) '*Format complete.'
use "NTFS 20 TB" X NTFS HUGE
close-app; drop "$w\huge.vhdx"; Remove-Item "$w\huge.vhdx"

"--- ReFS"
make "$w\refs.vhdx" 10240 gpt X
start-app X:
check "default file system" (current $idFs) NTFS
check "ReFS" (run ReFS 0 'a/b "c" & d') '*Format complete.'
use "ReFS" X ReFS 'a/b "c" & d' 4096
check "current file system" (current $idFs) ReFS
check "ReFS, no label" (run ReFS 65536 '') '*Format complete.'
use "ReFS, no label" X ReFS '' 65536
foreach ($f in 'NTFS', 'exFAT', 'FAT32') {
    check "$f over ReFS" (run $f 0 OLD) '*Format complete.'
    use "$f over ReFS" X $f OLD
    check "ReFS over $f" (run ReFS 0 NEW) '*Format complete.'
    use "ReFS over $f" X ReFS NEW
}
$h = [IO.File]::Open("X:\open.txt", 'Create', 'ReadWrite', 'ReadWrite')
check "in use, no" (run ReFS 0 A @(6, 7)) '*Dismount and format it anyway?'
check "still the old volume" (Get-Volume X).FileSystemLabel NEW
check "in use, ReFS" (run ReFS 0 FORCED @(6, 6)) '*anyway? | Format complete.'
try { $h.Close() } catch { }
use "in use, ReFS" X ReFS FORCED
check "ReFS, all sectors" (run ReFS 0 FULL @(6) 0) '*Format complete.'
use "ReFS, all sectors" X ReFS FULL
close-app; drop "$w\refs.vhdx"; Remove-Item "$w\refs.vhdx"
make "$w\refs.vhdx" 400 mbr X
start-app X:
check "ReFS too small" (run ReFS 0 X) '*too small for this file system*'
close-app; drop "$w\refs.vhdx"; Remove-Item "$w\refs.vhdx"

"--- FAT and UDF"
make "$w\fat.vhdx" 5000 mbr X
function resize($mb) {
    dp "select vdisk file=$w\fat.vhdx" "clean" "convert mbr" "create partition primary size=$mb" "assign letter=X"; Start-Sleep 3
}
foreach ($t in @(8, 2048), @(100, 2048), @(2000, 32768), @(4095, 65536)) {
    resize $t[0]; start-app X:
    check "FAT, $($t[0]) MB" (run FAT 0 'old card') '*Format complete.'
    use "FAT, $($t[0]) MB" X FAT 'OLD CARD' $t[1]
    check "FAT partition type" (Get-Partition -DriveLetter X).MbrType 14
    check "current file system" (current $idFs) FAT
    if ($t[0] -eq 4095) {
        check "FAT, not FAT32 instead" (run FAT 1024 X) '*too large for this file system*'
        check "still formatted" (Get-Volume X).FileSystemLabel 'OLD CARD'
        check "FAT over FAT32" (run FAT32 0 X) '*Format complete.'
        check "FAT over UDF" (run UDF 0 X) '*Format complete.'
        check "FAT again" (run FAT 65536 AGAIN) '*Format complete.'
        use "FAT again" X FAT AGAIN 65536
    }
    close-app
}
resize 4097; start-app X:
check "no FAT over 4 GB" (@(items $idFs) -contains 'FAT') False
check "UDF" (run UDF 0 'A label for UDF') '*Format complete.'
use UDF X UDF 'A label for UDF' 512
check "UDF partition type" (Get-Partition -DriveLetter X).MbrType 7
check "current file system" (current $idFs) UDF
foreach ($f in 'NTFS', 'exFAT', 'FAT32') {
    check "$f over UDF" (run $f 0 OLD) '*Format complete.'; use "$f over UDF" X $f OLD
    check "UDF over $f" (run UDF 0 NEW) '*Format complete.'; use "UDF over $f" X UDF NEW
}
$h = [IO.File]::Open("X:\open.txt", 'Create', 'ReadWrite', 'ReadWrite')
check "in use, UDF" (run UDF 0 FORCED @(6, 6)) '*anyway? | Format complete.'
try { $h.Close() } catch { }
close-app; resize 300; start-app X:
foreach ($f in 'FAT', 'UDF') {
    check "$f, bad label" (run $f 0 'a/b') '*characters that this file system*'
    check "$f, all sectors" (run $f 0 FULL @(6) 0) '*Format complete.'
    use "$f, all sectors" X $f FULL
}
close-app; drop "$w\fat.vhdx"; Remove-Item "$w\fat.vhdx"

"--- filesystems of libraries, checked on Linux afterwards"
foreach ($f in 'ext2', 'ext3', 'ext4', 'SampleFS', 'FAT32', 'FAT', 'UDF') {
    $file = "$Out\$f.vhd"
    make $file 300 mbr X fixed
    start-app X:
    check "$f too small" (run FAT32 32768 X) '*too small for this file system*'
    if ($f -notin 'FAT32', 'FAT', 'UDF') { foreach ($old in 'exFAT', 'NTFS', 'FAT32') { check "$f over $old, first $old" (run $old 0 OLD) '*Format complete.'; check "$f over $old" (run $f 0 OVER) '*Format complete.' } }
    check "$f" (run $f 0 TEST) '*Format complete.'
    close-app; drop $file
}

"--- Linux partition without a drive letter"
make "$w\linux.vhdx" 1000 gpt X
$p = Get-Partition -DriveLetter X
$sb = New-Object Text.StringBuilder 512
Add-Type -MemberDefinition '[DllImport("kernel32.dll", CharSet=CharSet.Unicode)] public static extern uint QueryDosDeviceW(string n, System.Text.StringBuilder t, uint c);' -Name K -Namespace N
[void][N.K]::QueryDosDeviceW('X:', $sb, 512); $dev = $sb.ToString()
dp "select vdisk file=$w\linux.vhdx" "select partition $($p.PartitionNumber)" "remove letter=X" "set id=0FC63DAF-8483-4772-8E79-3D69D8477DE4 override"
start-app $dev
check "device" (current $idDrive) $dev.Split("\")[-1]
check "file systems" ((items $idFs) -join ' ') 'FAT32 ext2 ext3 ext4 SampleFS'
check "FAT32" (run FAT32 0 LINUX) '*Format complete.'
close-app
Update-Disk $p.DiskNumber
$q = Get-Partition -DiskNumber $p.DiskNumber -PartitionNumber $p.PartitionNumber
check "partition type" $q.GptType '{ebd0a0a2-b9e5-4433-87c0-68b6b72699c7}'
check "unique id unchanged" $q.Guid $p.Guid
drop "$w\linux.vhdx"

"--- partition types of other systems"
$basic = '{ebd0a0a2-b9e5-4433-87c0-68b6b72699c7}'
$hfs = '{48465300-0000-11aa-aa11-00306543ecac}'; $apfs = '{7c3457ef-0000-11aa-aa11-00306543ecac}'
$linux = '{0fc63daf-8483-4772-8e79-3d69d8477de4}'; $lhome = '{933ac7e1-2eb4-4f13-b844-0e14e2aef915}'
$solaris = '{6a898cc3-1dd2-11b2-99a6-080020736631}'
function type-of($d, $n) { $q = Get-Partition -DiskNumber $d -PartitionNumber $n; if ($q.GptType) { $q.GptType } else { $q.MbrType } }
Add-Type -Namespace N -Name D -MemberDefinition @"
[DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool DefineDosDeviceW(int f, string n, string t);
[DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern uint QueryDosDeviceW(string n, System.Text.StringBuilder t, uint c);
"@
# Windows gives no letters to these partitions, and doesn't free one that is
# assigned to them when the disk is removed. So the letters are only defined here.
function set-letters {
    $script:links = @{}
    for ($i = 0; $i -lt $parts.Count; $i++) {
        $sb = New-Object Text.StringBuilder 512; [void][N.D]::QueryDosDeviceW("Harddisk${disk}Partition$($parts[$i])", $sb, 512)
        $links["$('KLMNOPQRST'[$i]):"] = "$sb"
        if (!"$sb" -or ![N.D]::DefineDosDeviceW(1, "$('KLMNOPQRST'[$i]):", "$sb")) { "FAIL no letter for partition $($parts[$i])"; $script:bad++ }
    }
}
function remove-letters { foreach ($l in @($links.Keys)) { if (![N.D]::DefineDosDeviceW(7, $l, $links[$l])) { "FAIL $l is still there"; $script:bad++ } }; $script:links = @{} }
# partitions of a type, each with a letter, as after an access with a Mac driver
function make-type($style, $type, $n, $mb = 2000) {
    $logical = $style -eq 'mbr' -and $n -gt 3; $id = "$type".Trim('{}')
    dp "create vdisk file=$w\type.vhdx maximum=$($n * ($mb + 100) + 100) type=expandable" "select vdisk file=$w\type.vhdx" "attach vdisk" "convert $style"
    $script:disk = (Get-DiskImage "$w\type.vhdx").Number
    $lines = @("select disk $disk"); if ($logical) { $lines += 'create partition extended' }
    # a logical partition can only get its type afterwards, without a letter until then
    for ($i = 0; $i -lt $n; $i++) { $lines += if ($logical) { "create partition logical size=$mb", "set id=$id override" } else { "create partition primary size=$mb id=$id" } }
    dp 'automount disable'; dp @lines; Start-Sleep 3
    dp "select vdisk file=$w\type.vhdx" 'detach vdisk' 'automount enable' "select vdisk file=$w\type.vhdx" 'attach vdisk'; Start-Sleep 5
    $script:disk = (Get-DiskImage "$w\type.vhdx").Number
    $script:parts = @(Get-Partition -DiskNumber $disk | ? { $_.Size -gt ($mb - 100) * 1MB -and $_.Size -lt ($mb + 50) * 1MB } | sort Offset | select -Expand PartitionNumber)
    if ($parts.Count -ne $n) { "FAIL $($parts.Count) partitions, expected $n"; exit 1 }
    set-letters
}
function replug { remove-letters; drop "$w\type.vhdx"; Start-Sleep 2; dp "select vdisk file=$w\type.vhdx" "attach vdisk"; Start-Sleep 5; $script:disk = (Get-DiskImage "$w\type.vhdx").Number }
function drop-type { remove-letters; drop "$w\type.vhdx"; Remove-Item "$w\type.vhdx" }
function letter-of($n) { "$((Get-Partition -DiskNumber $disk -PartitionNumber $n).DriveLetter)".Trim([char]0, ' ') }
foreach ($n in 'APFS', 'HFS+', 'FATX') { add $n $Sample '4096' }
$formats = 'NTFS', 'exFAT', 'FAT32', 'FAT', 'UDF', 'ReFS', 'ext4', 'APFS', 'HFS+', 'FATX'
$types = @('gpt', $hfs), @('mbr', 'af')
if ($AllTypes) { $types += @('gpt', $basic), @('gpt', $apfs), @('gpt', $linux), @('gpt', $lhome), @('gpt', $solaris), @('mbr', '07'), @('mbr', '83') }
foreach ($t in $types) {
    $style, $type = $t; $name = "$style $($type.Substring(0, [math]::Min(9, $type.Length)).Trim('{'))"
    make-type $style $type $formats.Count
    for ($i = 0; $i -lt $formats.Count; $i++) {
        $f = $formats[$i]; $l = 'KLMNOPQRST'[$i]
        $want = if ($style -eq 'gpt') { $basic } elseif ($f -eq 'FAT32') { 12 } elseif ($f -eq 'FAT') { 14 } else { 7 }
        if ($f -in 'APFS', 'HFS+' -and $type -in $hfs, $apfs) { $want = $type }
        if ($f -in 'APFS', 'HFS+' -and $type -eq 'af') { $want = 175 }
        if ($f -eq 'ext4' -and $type -in $linux, $lhome) { $want = $type }
        if ($f -eq 'ext4' -and $type -eq '83') { $want = 131 }
        $id = (Get-Partition -DiskNumber $disk -PartitionNumber $parts[$i]).Guid
        start-app "${l}:"
        check "$name, $f" (run $f 0 TYPE) '*Format complete.'
        close-app; Update-Disk $disk
        check "$name, $f, type" (type-of $disk $parts[$i]) $want
        check "$name, $f, unique id" ((Get-Partition -DiskNumber $disk -PartitionNumber $parts[$i]).Guid -eq $id) True
        if ($i -lt 6) {
            # Get-Volume and Write-VolumeCache don't find a volume of a changed type before the replug
            $b = [Text.Encoding]::ASCII.GetBytes($f); $h = [IO.File]::Create("${l}:\kept.txt"); $h.Write($b, 0, $b.Length); $h.Flush($true); $h.Close()
        }
    }
    # Windows chooses a letter the first time, and has to keep it after that
    $first = @{}
    foreach ($turn in 1, 2) {
        replug
        for ($i = 0; $i -lt $formats.Count; $i++) {
            $f = $formats[$i]; $got = letter-of $parts[$i]
            if ($turn -eq 1) { $first[$i] = $got }
            # a type that fits its filesystem is left to the driver
            if ((type-of $disk $parts[$i]) -notin $basic, 7, 12, 14) { "     $name, $f, letter after replug ${turn}: '$got'"; continue }
            check "$name, $f, letter after replug $turn" $got $(if ($turn -eq 1) { '[A-Z]' } else { $first[$i] })
            if ($i -lt 6 -and $got) { check "$name, $f, file after replug $turn" (Get-Content "${got}:\kept.txt" -ErrorAction SilentlyContinue) $f }
        }
    }
    drop-type
}
"--- the type stays when the format does not succeed"
foreach ($t in @('gpt', $hfs, $hfs), @('mbr', 'af', 175)) {
    make-type $t[0] $t[1] 1
    start-app K:
    check "$($t[0]), answer no" (run NTFS 0 X @(7)) 'ALL DATA*'
    check "$($t[0]), bad label" (run FAT32 0 'a/b') '*characters that this file system*'
    check "$($t[0]), too small" (run FAT32 65536 X) '*too small for this file system*'
    close-app; Update-Disk $disk
    check "$($t[0]), type" (type-of $disk $parts[0]) $t[2]
    drop-type
    # large enough that the format doesn't end first
    make-type $t[0] $t[1] 1 100000
    start-app K:
    foreach ($f in 'FAT32', 'NTFS') {
        pick $idFs $f; [void][UI]::SendMessageW([UI]::GetDlgItem((main), $idQuick), 0xF1, [IntPtr]0, [IntPtr]0)
        press (main) 1; for ($i = 0; $i -lt 50 -and !(box); $i++) { Start-Sleep -Milliseconds 100 }
        press (box) 6; Start-Sleep 2; press (main) 2
        for ($i = 0; $i -lt 600; $i++) { Start-Sleep -Milliseconds 100; if ([UI]::IsWindowEnabled([UI]::GetDlgItem((main), 1))) { break } }
        check "$($t[0]), cancel $f" ([UI]::Text([UI]::GetDlgItem((main), $idLog))) '*Cancelled. The*'
    }
    close-app; Update-Disk $disk
    check "$($t[0]), type after cancel" (type-of $disk $parts[0]) $t[2]
    drop-type
}
"--- protected partitions"
foreach ($t in @('gpt', '{c12a7328-f81f-11d2-ba4b-00a0c93ec93b}'), @('gpt', '{de94bba4-06d1-4d40-a16a-bfd50179d6ac}'), @('mbr', '27')) {
    make-type $t[0] $t[1] 1
    start-app K:; check "$($t -join ' ')" (box-text (box)) "This drive can't be formatted.*"
    press (box) 2; [void]$app.WaitForExit(10000)
    drop-type
}
foreach ($n in 'APFS', 'HFS+', 'FATX') { Remove-Item "$key\$n" -Recurse }

"--- refused drives"
subst S: C:\Windows\Temp
foreach ($d in 'C:', 'S:') {
    start-app $d; check "$d" (box-text (box)) "This drive can't be formatted.*"
    press (box) 2; [void]$app.WaitForExit(10000)
}
start-app; check "subst drive not in the list" @(@(items $idDrive) -like 'S:*').Count 0; close-app
subst S: /d

"--- removal"
Start-Process "$env:ProgramFiles\VolFormat\Uninstall.exe" /S -Wait; Start-Sleep 5
check "program" (Test-Path $exe) False
check "menu" (Test-Path HKLM:\SOFTWARE\Classes\Drive\shell\VolFormat) False
check "file systems of drivers are kept" (Test-Path "$key\ext4") True

"failed: $script:bad"
exit $script:bad
