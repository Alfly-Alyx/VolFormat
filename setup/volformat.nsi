; Installation program of VolFormat.
;
; First compile VolFormat.sln in Release for x86, x64 and ARM64, then run
; "makensis volformat.nsi". This creates VolFormat-setup.exe.
;
; "VolFormat-setup.exe /S" installs without a window. The exit code is 0 only
; if everything is installed. Drivers can use this, see
; docs/adding-a-filesystem.md.

Unicode true
!include "MUI2.nsh"
!include "x64.nsh"

!define NAME        "VolFormat"
!define VERSION     "1.0.1"
!define BUILD       "..\build\Release"
!define UNINSTALL   "Software\Microsoft\Windows\CurrentVersion\Uninstall\${NAME}"
!define MENU        "Software\Classes\Drive\shell\${NAME}"

Name "${NAME} ${VERSION}"
OutFile "${NAME}-setup.exe"
RequestExecutionLevel admin
ShowInstDetails show

!define MUI_ICON "..\src\VolFormat.ico"
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; The program must have the architecture of Windows, because it loads the
; libraries of the filesystem drivers.
!macro Architecture un
Function ${un}.onInit
    SetShellVarContext all
    StrCpy $INSTDIR "$PROGRAMFILES32\${NAME}"
    ${If} ${RunningX64}
    ${OrIf} ${IsNativeARM64}
        SetRegView 64
        StrCpy $INSTDIR "$PROGRAMFILES64\${NAME}"
    ${EndIf}
FunctionEnd
!macroend
!insertmacro Architecture ""
!insertmacro Architecture "un"

Section
    ClearErrors
    SetOutPath $INSTDIR
    ${If} ${IsNativeARM64}
        File "${BUILD}\ARM64\VolFormat.exe"
    ${ElseIf} ${IsNativeAMD64}
        File "${BUILD}\x64\VolFormat.exe"
    ${Else}
        File "${BUILD}\x86\VolFormat.exe"
    ${EndIf}
    File /oname=LICENSE.txt "..\LICENSE"
    ; for example when VolFormat is running
    ${If} ${Errors}
        SetErrorLevel 3
        Abort "The files could not be written."
    ${EndIf}
    CreateShortcut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\VolFormat.exe"

    ; the entry in the right-click menu of the drives in the Explorer
    WriteRegStr HKLM "${MENU}" "" "Format (more file systems)..."
    WriteRegStr HKLM "${MENU}" "Icon" "$INSTDIR\VolFormat.exe"
    WriteRegStr HKLM "${MENU}" "HasLUAShield" ""
    WriteRegStr HKLM "${MENU}\command" "" '"$INSTDIR\VolFormat.exe" "%1"'

    WriteUninstaller "$INSTDIR\Uninstall.exe"
    WriteRegStr HKLM "${UNINSTALL}" "DisplayName" "${NAME}"
    WriteRegStr HKLM "${UNINSTALL}" "DisplayVersion" "${VERSION}"
    WriteRegStr HKLM "${UNINSTALL}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKLM "${UNINSTALL}" "DisplayIcon" "$INSTDIR\VolFormat.exe"
    WriteRegStr HKLM "${UNINSTALL}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegStr HKLM "${UNINSTALL}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
    WriteRegDWORD HKLM "${UNINSTALL}" "NoModify" 1
    WriteRegDWORD HKLM "${UNINSTALL}" "NoRepair" 1
SectionEnd

Section "Uninstall"
    Delete "$SMPROGRAMS\${NAME}.lnk"
    Delete "$INSTDIR\VolFormat.exe"
    Delete "$INSTDIR\LICENSE.txt"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKLM "${MENU}"
    DeleteRegKey HKLM "${UNINSTALL}"

    ; the filesystems belong to their drivers, only delete empty keys
    DeleteRegKey /ifempty HKLM "Software\VolFormat\FileSystems"
    DeleteRegKey /ifempty HKLM "Software\VolFormat"
SectionEnd
