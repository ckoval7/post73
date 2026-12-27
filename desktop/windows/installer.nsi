; The Windows installer. tools/build-desktop-windows.sh runs it:
;   makensis -DVERSION=0.1.0 -DFILES=folder -DOUTFILE=setup.exe installer.nsi
;
; For a signed release it runs twice (.github/workflows/release.yml). The first
; run adds -DKEEP_UNINSTALLER=file, which saves the uninstaller so it can be
; signed. The second adds -DSIGNED_UNINSTALLER=file and packs that one.
;
; It installs for the current user only, so it needs no administrator. Mail,
; settings and logs live elsewhere and are left alone, also when uninstalling.

Unicode true
Target amd64-unicode           ; As the program itself: there is no 32-bit build.
!include "MUI2.nsh"
!include "FileFunc.nsh"

!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\BetterARDOP"

Name "Better ARDOP"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\Better ARDOP"
InstallDirRegKey HKCU "${KEY}" "InstallLocation"
RequestExecutionLevel user
SetCompressor /SOLID lzma
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "Better ARDOP"
VIAddVersionKey "FileDescription" "Better ARDOP setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "MIT License"

!define MUI_ICON "better-ardop.ico"
!define MUI_UNICON "better-ardop.ico"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\better-ardop.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start Better ARDOP"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; A running program's file cannot be opened for writing. The modem is checked
; too: it may be keying a radio, and is the last of the three to stop.
!macro CHECK_CLOSED un
Function ${un}CheckClosed
	again:
	StrCpy $1 0
	ClearErrors
	IfFileExists "$INSTDIR\better-ardop.exe" 0 +5
	FileOpen $0 "$INSTDIR\better-ardop.exe" a
	IfErrors 0 +2
	StrCpy $1 1
	FileClose $0
	ClearErrors
	IfFileExists "$INSTDIR\ardopb.exe" 0 +5
	FileOpen $0 "$INSTDIR\ardopb.exe" a
	IfErrors 0 +2
	StrCpy $1 1
	FileClose $0
	StrCmp $1 0 closed
	MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Better ARDOP is running. Close it, then choose Retry." /SD IDCANCEL IDRETRY again
	SetErrorLevel 2
	Quit
	closed:
	ClearErrors
FunctionEnd
!macroend
!insertmacro CHECK_CLOSED ""
!insertmacro CHECK_CLOSED "un."

!ifdef KEEP_UNINSTALLER
	!uninstfinalize 'cp "%1" "${KEEP_UNINSTALLER}"'
!endif

Section
	Call CheckClosed
	SetOutPath "$INSTDIR"
	File /r "${FILES}\*"
!ifdef SIGNED_UNINSTALLER
	!pragma warning disable 6020   ; "WriteUninstaller never used"
	File "/oname=uninstall.exe" "${SIGNED_UNINSTALLER}"
!else
	WriteUninstaller "$INSTDIR\uninstall.exe"
!endif
	CreateShortcut "$SMPROGRAMS\Better ARDOP.lnk" "$INSTDIR\better-ardop.exe"
	WriteRegStr HKCU "${KEY}" "DisplayName" "Better ARDOP"
	WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VERSION}"
	WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\better-ardop.exe"
	WriteRegStr HKCU "${KEY}" "Publisher" "Better ARDOP"
	WriteRegStr HKCU "${KEY}" "InstallLocation" "$INSTDIR"
	WriteRegStr HKCU "${KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
	WriteRegStr HKCU "${KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
	WriteRegDWORD HKCU "${KEY}" "NoModify" 1
	WriteRegDWORD HKCU "${KEY}" "NoRepair" 1
	${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
	IntFmt $0 "0x%08X" $0
	WriteRegDWORD HKCU "${KEY}" "EstimatedSize" "$0"
SectionEnd

; Only what was installed: someone may have chosen a folder with other files.
Section "Uninstall"
	Call un.CheckClosed
	!include "${UNINSTALL_LIST}"
	Delete "$INSTDIR\uninstall.exe"
	RMDir "$INSTDIR"
	Delete "$SMPROGRAMS\Better ARDOP.lnk"
	DeleteRegKey HKCU "${KEY}"
SectionEnd
