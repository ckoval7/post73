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

!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Post73"

Name "Post73"
OutFile "${OUTFILE}"
InstallDir "$LOCALAPPDATA\Programs\Post73"
InstallDirRegKey HKCU "${KEY}" "InstallLocation"
RequestExecutionLevel user
SetCompressor /SOLID lzma
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "Post73"
VIAddVersionKey "FileDescription" "Post73 setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "MIT License"

!define MUI_ICON "post73.ico"
!define MUI_UNICON "post73.ico"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN "$INSTDIR\post73.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Start Post73"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

; A running program's file cannot be opened for writing. The modem is checked
; too: it may be keying a radio, and is the last of the three to stop.
!macro CHECK_FILE file
	ClearErrors
	IfFileExists "${file}" 0 +5
	FileOpen $0 "${file}" a
	IfErrors 0 +2
	StrCpy $1 1
	FileClose $0
!macroend
!macro CHECK_CLOSED un
Function ${un}CheckClosed
	again:
	StrCpy $1 0
	!insertmacro CHECK_FILE "$INSTDIR\post73.exe"
	!insertmacro CHECK_FILE "$INSTDIR\ardopb.exe"
	StrCmp $1 0 closed
	MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Post73 is running. Close it, then choose Retry." /SD IDCANCEL IDRETRY again
	SetErrorLevel 2
	Quit
	closed:
	ClearErrors
FunctionEnd
!macroend
!insertmacro CHECK_CLOSED ""
!insertmacro CHECK_CLOSED "un."

; This app was called Better ARDOP up to version 0.4. Its uninstaller leaves mail
; and settings alone, and Post73 takes those over when it starts.
!define OLD_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\BetterARDOP"
Function RemoveOldName
	ReadRegStr $2 HKCU "${OLD_KEY}" "InstallLocation"
	StrCmp $2 "" done
	IfFileExists "$2\uninstall.exe" 0 forget
	again:
	StrCpy $1 0
	!insertmacro CHECK_FILE "$2\better-ardop.exe"
	!insertmacro CHECK_FILE "$2\ardopb.exe"
	StrCmp $1 0 closed
	MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Better ARDOP, the earlier version of this app, is running. Close it, then choose Retry." /SD IDCANCEL IDRETRY again
	SetErrorLevel 2
	Quit
	closed:
	ClearErrors
	; With _? it runs in place, so that ExecWait waits for it. It then cannot
	; delete itself.
	ExecWait '"$2\uninstall.exe" /S _?=$2' $3
	IfErrors failed
	StrCmp $3 0 0 failed
	Delete "$2\uninstall.exe"
	RMDir "$2"
	forget:
	Delete "$SMPROGRAMS\Better ARDOP.lnk"
	DeleteRegKey HKCU "${OLD_KEY}"
	Goto done
	failed:
	DetailPrint "Better ARDOP could not be removed. Uninstall it in Windows Settings."
	done:
	ClearErrors
FunctionEnd

!ifdef KEEP_UNINSTALLER
	!uninstfinalize 'cp "%1" "${KEEP_UNINSTALLER}"'
!endif

Section
	Call CheckClosed
	Call RemoveOldName
	SetOutPath "$INSTDIR"
	File /r "${FILES}\*"
!ifdef SIGNED_UNINSTALLER
	!pragma warning disable 6020   ; "WriteUninstaller never used"
	File "/oname=uninstall.exe" "${SIGNED_UNINSTALLER}"
!else
	WriteUninstaller "$INSTDIR\uninstall.exe"
!endif
	CreateShortcut "$SMPROGRAMS\Post73.lnk" "$INSTDIR\post73.exe"
	WriteRegStr HKCU "${KEY}" "DisplayName" "Post73"
	WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VERSION}"
	WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\post73.exe"
	WriteRegStr HKCU "${KEY}" "Publisher" "Post73"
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
	Delete "$SMPROGRAMS\Post73.lnk"
	DeleteRegKey HKCU "${KEY}"
SectionEnd
