; Installation program of VolFormat.
;
; First compile VolFormat.sln in Release for x86, x64 and ARM64, then run
; "makensis volformat.nsi". This creates VolFormat-setup.exe.
;
; "VolFormat-setup.exe /S" installs without a window. The exit code is 0 only
; if everything is installed, or a newer version already is. Drivers can use
; this, see docs/adding-a-filesystem.md. defrag.com is only installed if the
; user selects it, or with /DEFRAG=1. An update keeps what is there, and
; /DEFRAG=0 removes it.

Unicode true
!include "MUI2.nsh"
!include "x64.nsh"
!include "WordFunc.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "Sections.nsh"

!define NAME        "VolFormat"
!define VERSION     "1.1"
!define BUILD       "..\build\Release"
!define UNINSTALL   "Software\Microsoft\Windows\CurrentVersion\Uninstall\${NAME}"
!define CHECKERS    "Software\VolFormat\Checkers"
!define EXT4KEY     "ext2/ext3/ext4"
!define EXT4SIGNATURES "1080:53EF+1100:00000000 1080:53EF+1100:01000000"
!define IDS_MENU    400
!define MENU        "Software\Classes\Drive\shell\${NAME}"

Name "${NAME} ${VERSION}"
OutFile "${NAME}-setup.exe"
RequestExecutionLevel admin
ShowInstDetails show

!define MUI_ICON "..\src\VolFormat.ico"
!define MUI_COMPONENTSPAGE_SMALLDESC
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
; Windows selects its own language, and the first one if it is not here.
!include /CHARSET=UTF8 "lang\english.nsh"
!include /CHARSET=UTF8 "lang\french.nsh"

Var System      ; the system directory of Windows, seen from this 32-bit program

; The program must have the architecture of Windows, because it loads the
; libraries of the filesystem drivers.
!macro Architecture un
Function ${un}.onInit
    SetShellVarContext all
    StrCpy $INSTDIR "$PROGRAMFILES32\${NAME}"
    StrCpy $System $SYSDIR
    ${If} ${RunningX64}
    ${OrIf} ${IsNativeARM64}
        SetRegView 64
        StrCpy $INSTDIR "$PROGRAMFILES64\${NAME}"
        StrCpy $System "$WINDIR\sysnative"
    ${EndIf}
    !if "${un}" == ""
        Call CheckVersion
        Call SelectDefrag
    !endif
FunctionEnd
!macroend

; A driver can have the address of an old version in its installation program.
Function CheckVersion
    ReadRegStr $0 HKLM "${UNINSTALL}" "DisplayVersion"
    ${If} $0 != ""
        ${VersionCompare} $0 "${VERSION}" $1
        ${If} $1 = 1
            MessageBox MB_OK|MB_ICONINFORMATION "$(Newer)" /SD IDOK
            SetErrorLevel 0
            Quit
        ${EndIf}
    ${EndIf}
FunctionEnd

!insertmacro Architecture ""
!insertmacro Architecture "un"

; uraw.dll is for chkdsk, see chkdsk/uraw.c. Windows has no file with this
; name, but another program can have put one there. That one is never touched,
; except the one of Ext4Fsd, which is a copy of its uext4.dll.

; defrag.com is for defrag, see defrag/defrag.c. It is treated in the same way.

!macro SystemFunctions un
; $0: 1 if the file $8 in the system directory is the one of VolFormat, its
; InternalName is $9
Function ${un}IsOurs
    StrCpy $0 0
    System::Call 'version::GetFileVersionInfoSizeW(w "$System\$8", p 0) i .r1'
    ${If} $1 > 0
        System::Alloc $1
        Pop $2
        System::Call 'version::GetFileVersionInfoW(w "$System\$8", i 0, i r1, p r2) i .r3'
        ${If} $3 <> 0
            StrCpy $5 ""
            StrCpy $6 ""
            System::Call 'version::VerQueryValueW(p r2, w "\StringFileInfo\040904b0\ProductName", *p .r4, *i .r7) i .r3'
            ${If} $3 <> 0
                System::Call '*$4(&w32 .r5)'
            ${EndIf}
            System::Call 'version::VerQueryValueW(p r2, w "\StringFileInfo\040904b0\InternalName", *p .r4, *i .r7) i .r3'
            ${If} $3 <> 0
                System::Call '*$4(&w16 .r6)'
            ${EndIf}
            ${If} $5 == "${NAME}"
            ${AndIf} $6 == $9
                StrCpy $0 1
            ${EndIf}
        ${EndIf}
        System::Free $2
    ${EndIf}
FunctionEnd

; Moves the file $8 away. This is also possible while it is in use, it is then
; deleted at the next start of Windows. The error flag is set if it is still
; there.
Function ${un}MoveAway
    Push $1
    ClearErrors
    GetTempFileName $1 $System
    Delete $1
    ClearErrors
    Rename "$System\$8" $1
    ; looking at the error flag also clears it
    ${If} ${Errors}
        SetErrors
    ${Else}
        ; the path for the next start must be the real one
        ${GetFileName} $1 $1
        ${If} $System != $SYSDIR
            ${DisableX64FSRedirection}
        ${EndIf}
        Delete /REBOOTOK "$SYSDIR\$1"
        ${If} $System != $SYSDIR
            ${EnableX64FSRedirection}
        ${EndIf}
        ClearErrors
    ${EndIf}
    Pop $1
FunctionEnd
!macroend
!insertmacro SystemFunctions ""
!insertmacro SystemFunctions "un."

; $0: 1 if uraw.dll and uext4.dll have the same content
Function IsUrawOfExt4Fsd
    StrCpy $0 0
    ClearErrors
    FileOpen $1 "$System\uraw.dll" r
    FileOpen $2 "$System\uext4.dll" r
    ${IfNot} ${Errors}
        FileSeek $1 0 END $3
        FileSeek $2 0 END $4
        ${If} $3 = $4
            FileSeek $1 0
            FileSeek $2 0
            StrCpy $0 1
            ${Do}
                ClearErrors
                FileReadByte $1 $5
                ${If} ${Errors}
                    ${ExitDo}
                ${EndIf}
                FileReadByte $2 $6
                ${If} $5 != $6
                    StrCpy $0 0
                    ${ExitDo}
                ${EndIf}
            ${Loop}
        ${EndIf}
    ${EndIf}
    FileClose $1
    FileClose $2
    ClearErrors
FunctionEnd

; Ext4Fsd doesn't write a key for the common uraw.dll. Without one chkdsk would
; no longer work for ext2, ext3 and ext4, so do it here if it is missing.
Function RegisterExt4Fsd
    StrCpy $1 0
    ${Do}
        EnumRegKey $2 HKLM "${CHECKERS}" $1
        ${If} $2 == ""
            ${ExitDo}
        ${EndIf}
        ReadRegStr $3 HKLM "${CHECKERS}\$2" "Library"
        ExpandEnvStrings $3 $3
        ${If} $3 == "$SYSDIR\uext4.dll"
            ClearErrors
            Return
        ${EndIf}
        IntOp $1 $1 + 1
    ${Loop}
    ClearErrors
    WriteRegStr HKLM "${CHECKERS}\${EXT4KEY}" "Signatures" "${EXT4SIGNATURES}"
    WriteRegStr HKLM "${CHECKERS}\${EXT4KEY}" "Library" "$SYSDIR\uext4.dll"
    WriteRegDWORD HKLM "${UNINSTALL}" "Ext4Key" 1
FunctionEnd

; Writes a file into the system directory, at the end of a function. The error
; flag is set if it could not be written.
!macro WriteSystemFile FILE
    ; first complete under another name
    ClearErrors
    ${If} ${IsNativeARM64}
        File "/oname=$System\${FILE}.new" "${BUILD}\ARM64\${FILE}"
    ${ElseIf} ${IsNativeAMD64}
        File "/oname=$System\${FILE}.new" "${BUILD}\x64\${FILE}"
    ${Else}
        File "/oname=$System\${FILE}.new" "${BUILD}\x86\${FILE}"
    ${EndIf}
    ${If} ${Errors}
        Goto failed
    ${EndIf}
    ${If} ${FileExists} "$System\${FILE}"
        Call MoveAway
        ${If} ${Errors}
            Goto failed
        ${EndIf}
    ${EndIf}
    Rename "$System\${FILE}.new" "$System\${FILE}"
    ${If} ${Errors}
        Goto failed
    ${EndIf}
    Return

failed:
    Delete "$System\${FILE}.new"
    SetErrors
!macroend

; The error flag is set if the file could not be written.
Function InstallUraw
    StrCpy $8 "uraw.dll"
    StrCpy $9 "uraw"
    ${If} ${FileExists} "$System\uraw.dll"
        Call IsOurs
        ${If} $0 = 0
            Call IsUrawOfExt4Fsd
            ${If} $0 = 0
                DetailPrint "$(ForeignUraw)"
                ClearErrors
                Return
            ${EndIf}
        ${EndIf}
    ${EndIf}
    ; the first uext4.dll that can check a volume came together with e2fsck.exe
    ${If} ${FileExists} "$System\uext4.dll"
    ${AndIf} ${FileExists} "$System\e2fsck.exe"
        Call RegisterExt4Fsd
    ${EndIf}

    !insertmacro WriteSystemFile "uraw.dll"
FunctionEnd

; The error flag is set if the file could not be written.
Function InstallDefrag
    StrCpy $8 "defrag.com"
    StrCpy $9 "defrag"
    ${If} ${FileExists} "$System\defrag.com"
        Call IsOurs
        ${If} $0 = 0
            DetailPrint "$(ForeignDefrag)"
            ClearErrors
            Return
        ${EndIf}
    ${EndIf}
    !insertmacro WriteSystemFile "defrag.com"
FunctionEnd

Section "${NAME}" SEC_MAIN
    SectionIn RO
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
    ${If} ${Errors}
        SetErrors
    ${Else}
        Call InstallUraw
    ${EndIf}
    ; for example when VolFormat is running
    ${If} ${Errors}
        SetErrorLevel 3
        Abort "$(NotWritten)"
    ${EndIf}
    CreateShortcut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\VolFormat.exe"

    ; the entry in the right-click menu of the drives in the Explorer
    ; in the language of each user, IDS_MENU in resource.h
    WriteRegStr HKLM "${MENU}" "" "Format (more file systems)..."
    WriteRegStr HKLM "${MENU}" "MUIVerb" "@$INSTDIR\VolFormat.exe,-${IDS_MENU}"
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

; Not selected by default. "defrag" then starts this file instead of defrag.exe,
; also for scripts and for the disks of Windows, so the user must want it.
Section /o "$(DefragName)" SEC_DEFRAG
    Call InstallDefrag
    ${If} ${Errors}
        SetErrorLevel 3
        Abort "$(NotWritten)"
    ${EndIf}
SectionEnd

; the user does not want it any more
Section "-"
    ${IfNot} ${SectionIsSelected} ${SEC_DEFRAG}
    ${AndIf} ${FileExists} "$System\defrag.com"
        StrCpy $8 "defrag.com"
        StrCpy $9 "defrag"
        Call IsOurs
        ${If} $0 = 1
            Call MoveAway
            ${If} ${Errors}
                SetErrorLevel 3
                Abort "$(NotWritten)"
            ${EndIf}
        ${EndIf}
    ${EndIf}
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
    !insertmacro MUI_DESCRIPTION_TEXT ${SEC_MAIN} "$(MainText)"
    !insertmacro MUI_DESCRIPTION_TEXT ${SEC_DEFRAG} "$(DefragText)"
!insertmacro MUI_FUNCTION_DESCRIPTION_END

; An update keeps defrag.com. A driver that installs VolFormat with /S does not
; add it.
Function SelectDefrag
    StrCpy $8 "defrag.com"
    StrCpy $9 "defrag"
    StrCpy $0 0
    ${If} ${FileExists} "$System\defrag.com"
        Call IsOurs
    ${EndIf}
    ${GetParameters} $1
    ClearErrors
    ${GetOptions} $1 "/DEFRAG=" $2
    ${IfNot} ${Errors}
        StrCpy $0 $2
    ${EndIf}
    ClearErrors
    ${If} $0 = 1
        !insertmacro SelectSection ${SEC_DEFRAG}
    ${EndIf}
FunctionEnd

; Deletes the key $0 in HKLM if there is nothing in it. "DeleteRegKey /ifempty"
; only looks for keys, and would also delete one that still has values.
Function un.DeleteEmptyKey
    EnumRegKey $1 HKLM $0 0
    ${If} $1 == ""
        ; the default value has an empty name too, so look at the error flag
        ClearErrors
        EnumRegValue $1 HKLM $0 0
        ${If} ${Errors}
            DeleteRegKey HKLM $0
        ${EndIf}
    ${EndIf}
    ClearErrors
FunctionEnd

; Removes what RegisterExt4Fsd has written. The key can also have the settings
; for the optimization of ext2, ext3 and ext4, these need the signatures.
Function un.UnregisterExt4Fsd
    ReadRegStr $1 HKLM "${CHECKERS}\${EXT4KEY}" "Library"
    ExpandEnvStrings $1 $1
    ${If} $1 == "$SYSDIR\uext4.dll"
        DeleteRegValue HKLM "${CHECKERS}\${EXT4KEY}" "Library"
        ReadRegStr $1 HKLM "${CHECKERS}\${EXT4KEY}" "OptimizeProgram"
        ReadRegStr $2 HKLM "${CHECKERS}\${EXT4KEY}" "Signatures"
        ${If} $1 == ""
        ${AndIf} $2 == "${EXT4SIGNATURES}"
            DeleteRegValue HKLM "${CHECKERS}\${EXT4KEY}" "Signatures"
        ${EndIf}
    ${EndIf}
    StrCpy $0 "${CHECKERS}\${EXT4KEY}"
    Call un.DeleteEmptyKey
FunctionEnd

Section "Uninstall"
    StrCpy $8 "defrag.com"
    StrCpy $9 "defrag"
    ${If} ${FileExists} "$System\defrag.com"
        Call un.IsOurs
        ${If} $0 = 1
            Call un.MoveAway
        ${EndIf}
    ${EndIf}
    StrCpy $8 "uraw.dll"
    StrCpy $9 "uraw"
    ${If} ${FileExists} "$System\uraw.dll"
        Call un.IsOurs
        ${If} $0 = 1
            Call un.MoveAway
            ${If} ${FileExists} "$System\uext4.dll"
            ${AndIf} ${FileExists} "$System\e2fsck.exe"
            ${AndIfNot} ${FileExists} "$System\uraw.dll"
                ; chkdsk goes on to work for Ext4Fsd, with its own file
                CopyFiles /SILENT "$System\uext4.dll" "$System\uraw.dll"
            ${EndIf}
        ${EndIf}
    ${EndIf}
    Delete "$SMPROGRAMS\${NAME}.lnk"
    Delete "$INSTDIR\VolFormat.exe"
    Delete "$INSTDIR\LICENSE.txt"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    ReadRegDWORD $0 HKLM "${UNINSTALL}" "Ext4Key"
    ${If} $0 = 1
    ${AndIfNot} ${FileExists} "$System\uext4.dll"
        Call un.UnregisterExt4Fsd
    ${EndIf}
    DeleteRegKey HKLM "${MENU}"
    DeleteRegKey HKLM "${UNINSTALL}"

    ; the filesystems belong to their drivers, only delete empty keys
    StrCpy $0 "Software\VolFormat\FileSystems"
    Call un.DeleteEmptyKey
    StrCpy $0 "${CHECKERS}"
    Call un.DeleteEmptyKey
    StrCpy $0 "Software\VolFormat"
    Call un.DeleteEmptyKey
SectionEnd
