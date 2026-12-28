; The texts of the installation program in English. To add a language, translate
; this file and include it in volformat.nsi.
!insertmacro MUI_LANGUAGE "English"
LangString Newer      ${LANG_ENGLISH} "${NAME} $0 is already installed, it is newer than this version."
LangString NotWritten ${LANG_ENGLISH} "The files could not be written."
LangString ForeignUraw ${LANG_ENGLISH} "uraw.dll belongs to another program and is not replaced."
LangString ForeignDefrag ${LANG_ENGLISH} "defrag.com belongs to another program and is not replaced."
LangString DefragName ${LANG_ENGLISH} "defrag for the disks of drivers"
LangString MainText ${LANG_ENGLISH} "Formats a disk with any filesystem that is installed."
LangString DefragText ${LANG_ENGLISH} "defrag X: also optimizes the disks of drivers. All other disks go to the defrag of Windows."
