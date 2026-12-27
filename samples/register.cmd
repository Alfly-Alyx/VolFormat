@echo off
rem Adds SampleFS to VolFormat, run this as administrator.
rem samplefs.dll must be in the same directory as this file.
set KEY=HKLM\SOFTWARE\VolFormat\FileSystems\SampleFS
if /i "%1" == "remove" (
    reg delete %KEY% /f
    exit /b
)
reg add %KEY% /v Library /t REG_SZ /d "%~dp0samplefs.dll" /f
reg add %KEY% /v BlockSizes /t REG_SZ /d "4096 8192" /f
reg add %KEY% /v LabelMax /t REG_DWORD /d 16 /f
