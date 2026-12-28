; SPDX-FileCopyrightText: 2026 ckoval7 and the Post73 contributors
; SPDX-License-Identifier: MIT
; The Windows installer. tools/build-desktop-windows.sh runs it:
;   makensis -DVERSION=0.1.0 -DFILES=folder -DOUTFILE=setup.exe installer.nsi
;
; For a signed release it runs twice (.github/workflows/release.yml). The first
; run adds -DKEEP_UNINSTALLER=file, which saves the uninstaller so it can be
; signed. The second adds -DSIGNED_UNINSTALLER=file and packs that one.
;
; It asks who to install for: "Just me", which needs no administrator, or
; "Everyone on this PC", in Program Files, which does. Setup itself starts without
; one, and for everyone it runs itself again as administrator. There is one copy at
; a time: choosing the other removes the first. A later version suggests what was
; chosen before.
;
; Without its window: /S, with /AllUsers or /CurrentUser. /AllUsers then has to be
; run as administrator, or it ends with exit code 3.
;
; Mail, settings and logs belong to each user, live elsewhere, and are left alone,
; also when uninstalling.

Unicode true
Target amd64-unicode           ; As the program itself: there is no 32-bit build.
!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "LogicLib.nsh"
!include "nsDialogs.nsh"

!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Post73"

Name "Post73"
OutFile "${OUTFILE}"
RequestExecutionLevel user
SetCompressor /SOLID lzma
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "Post73"
VIAddVersionKey "FileDescription" "Post73 setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "MIT License"

!define MUI_ICON "post73.ico"
!define MUI_UNICON "post73.ico"
Page custom WhoPage WhoPageLeave
!define MUI_PAGE_CUSTOMFUNCTION_SHOW FolderPageShow
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_TEXT "Start Post73"
!define MUI_FINISHPAGE_RUN_FUNCTION StartApp
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Var AllUsers     ; 1 to install for everyone.
Var GivenDir     ; The folder from /D= on the command line.
Var Token        ; Set in the copy that runs as administrator, by the one that started it.
Var MeButton
Var EveryoneButton

!macro IS_ADMIN result
	UserInfo::GetAccountType
	Pop ${result}
	${If} ${result} == "Admin"
		StrCpy ${result} 1
	${Else}
		StrCpy ${result} 0
	${EndIf}
!macroend

Function .onInit
	StrCpy $GivenDir $INSTDIR
	${GetParameters} $R0
	ClearErrors
	${GetOptions} $R0 "/Token=" $Token
	ReadRegStr $0 HKCU "${KEY}" "InstallLocation"
	ReadRegStr $1 HKLM "${KEY}" "InstallLocation"
	StrCpy $AllUsers 0
	${If} $0 == ""
	${AndIf} $1 != ""
		StrCpy $AllUsers 1
	${EndIf}
	ClearErrors
	${GetOptions} $R0 "/AllUsers" $0
	${IfNot} ${Errors}
		StrCpy $AllUsers 1
	${EndIf}
	ClearErrors
	${GetOptions} $R0 "/CurrentUser" $0
	${IfNot} ${Errors}
		StrCpy $AllUsers 0
	${EndIf}
	ClearErrors
	Call UseChoice
	${If} ${Silent}
	${AndIf} $AllUsers = 1
		!insertmacro IS_ADMIN $0
		${If} $0 = 0
			SetErrorLevel 3
			Quit
		${EndIf}
	${EndIf}
FunctionEnd

; From here on, SHCTX, $SMPROGRAMS and $INSTDIR are those of the choice.
Function UseChoice
	${If} $AllUsers = 1
		SetShellVarContext all
		StrCpy $INSTDIR "$PROGRAMFILES64\Post73"
	${Else}
		SetShellVarContext current
		StrCpy $INSTDIR "$LOCALAPPDATA\Programs\Post73"
	${EndIf}
	ReadRegStr $0 SHCTX "${KEY}" "InstallLocation"
	${If} $0 != ""
		StrCpy $INSTDIR $0
	${EndIf}
	${If} $GivenDir != ""
		StrCpy $INSTDIR $GivenDir
	${EndIf}
	ClearErrors
FunctionEnd

Function WhoPage
	${If} $Token != ""
		Abort   ; Answered already, before it became administrator.
	${EndIf}
	!insertmacro MUI_HEADER_TEXT "Who is Post73 for?" "You'll each have your own mail and settings either way."
	nsDialogs::Create 1018
	Pop $0
	${NSD_CreateRadioButton} 0 10u 100% 12u "Just &me"
	Pop $MeButton
	${NSD_CreateLabel} 12u 23u 95% 18u "You don't need admin rights."
	Pop $0
	${NSD_CreateRadioButton} 0 48u 100% 12u "&Everyone on this PC"
	Pop $EveryoneButton
	${NSD_CreateLabel} 12u 61u 95% 18u "Use this for a shared PC, like one at a club station. You need admin rights."
	Pop $0
	ReadRegStr $1 HKCU "${KEY}" "InstallLocation"
	ReadRegStr $2 HKLM "${KEY}" "InstallLocation"
	${If} $2 != ""
		${NSD_CreateLabel} 0 92u 100% 24u "Choosing Just me removes the shared copy of Post73. You need admin rights to remove it."
		Pop $0
	${ElseIf} $1 != ""
		${NSD_CreateLabel} 0 92u 100% 24u "You have your own copy of Post73. Choosing Everyone on this PC removes it."
		Pop $0
	${EndIf}
	${NSD_OnClick} $MeButton WhoClicked
	${NSD_OnClick} $EveryoneButton WhoClicked
	${If} $AllUsers = 1
		${NSD_Check} $EveryoneButton
		${NSD_SetFocus} $EveryoneButton
	${Else}
		${NSD_Check} $MeButton
		${NSD_SetFocus} $MeButton
	${EndIf}
	Push 0
	Call WhoClicked
	nsDialogs::Show
FunctionEnd

Function FolderPageShow
	${If} $Token != ""
		GetDlgItem $0 $HWNDPARENT 3
		EnableWindow $0 0   ; There is nothing to go back to.
	${EndIf}
FunctionEnd

; Windows' shield on the Next button, when it will ask for an administrator.
Function WhoClicked
	Pop $0
	${NSD_GetState} $EveryoneButton $1
	!insertmacro IS_ADMIN $2
	${If} $1 = ${BST_CHECKED}
	${AndIf} $2 = 0
		StrCpy $3 1
	${Else}
		StrCpy $3 0
	${EndIf}
	GetDlgItem $0 $HWNDPARENT 1
	SendMessage $0 0x160C 0 $3   ; BCM_SETSHIELD
FunctionEnd

Function WhoPageLeave
	${NSD_GetState} $EveryoneButton $0
	${If} $0 = ${BST_CHECKED}
		StrCpy $AllUsers 1
	${Else}
		StrCpy $AllUsers 0
	${EndIf}
	Call UseChoice
	GetDlgItem $0 $HWNDPARENT 1
	SendMessage $0 0x160C 0 0
	!insertmacro IS_ADMIN $0
	${If} $AllUsers = 0
	${OrIf} $0 = 1
		Return
	${EndIf}
	; The administrator may be another user, whose registry says nothing about this
	; one. So the copy that runs as administrator installs, and this one waits and
	; then removes what this user had. The token shows that it did install.
	System::Call "kernel32::GetTickCount()i.r4"
	HideWindow
	ClearErrors
	ExecShellWait "runas" "$EXEPATH" "/AllUsers /Token=$4"
	ClearErrors
	ReadRegStr $0 HKLM "${KEY}" "SetupToken"
	${If} $0 == $4
		Call RemoveUserCopies
		Quit
	${EndIf}
	ShowWindow $HWNDPARENT ${SW_SHOW}   ; Cancelled, or no administrator. Ask again.
	BringToFront
	Abort
FunctionEnd

; Not as administrator, even when setup is.
Function StartApp
	${If} $AllUsers = 1
		Exec '"$WINDIR\explorer.exe" "$INSTDIR\post73.exe"'
	${Else}
		Exec '"$INSTDIR\post73.exe"'
	${EndIf}
FunctionEnd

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

; Removes a copy that this user has of their own. $4 is its registry key, $5 its
; program, $6 its shortcut and $7 its name.
Function RemoveUserCopy
	ReadRegStr $2 HKCU $4 "InstallLocation"
	StrCmp $2 "" done
	StrCmp $2 $INSTDIR forget   ; The new one took its place.
	IfFileExists "$2\uninstall.exe" 0 forget
	again:
	StrCpy $1 0
	!insertmacro CHECK_FILE "$2\$5"
	!insertmacro CHECK_FILE "$2\ardopb.exe"
	StrCmp $1 0 closed
	MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "$7 is running. Close it, then choose Retry." /SD IDCANCEL IDRETRY again
	Goto failed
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
	SetShellVarContext current
	Delete "$SMPROGRAMS\$6"
	DeleteRegKey HKCU $4
	Goto done
	failed:
	MessageBox MB_OK|MB_ICONEXCLAMATION "Couldn't remove $7. Uninstall it in Windows Settings." /SD IDOK
	done:
	${If} $AllUsers = 1
		SetShellVarContext all
	${EndIf}
	ClearErrors
FunctionEnd

; This app was called Better ARDOP up to version 0.4. Its uninstaller leaves mail
; and settings alone, and Post73 takes those over when it starts.
Function RemoveUserCopies
	StrCpy $4 "Software\Microsoft\Windows\CurrentVersion\Uninstall\BetterARDOP"
	StrCpy $5 "better-ardop.exe"
	StrCpy $6 "Better ARDOP.lnk"
	StrCpy $7 "Better ARDOP (the earlier version of Post73)"
	Call RemoveUserCopy
	${If} $AllUsers = 1
		StrCpy $4 "${KEY}"
		StrCpy $5 "post73.exe"
		StrCpy $6 "Post73.lnk"
		StrCpy $7 "Post73 (Just me)"
		Call RemoveUserCopy
	${EndIf}
FunctionEnd

; Before installing for one user. Its uninstaller asks for the administrator.
Function RemoveSharedCopy
	ReadRegStr $2 HKLM "${KEY}" "InstallLocation"
	${If} $2 == ""
		Return
	${EndIf}
	${If} ${FileExists} "$2\uninstall.exe"
		DetailPrint "Removing the copy for everyone on this PC"
		ExecShellWait "runas" "$2\uninstall.exe" "/S"
		; It goes on in a copy of itself, so wait for the result.
		${For} $3 1 60
			ReadRegStr $4 HKLM "${KEY}" "InstallLocation"
			${If} $4 == ""
				ClearErrors
				Return
			${EndIf}
			Sleep 500
		${Next}
	${EndIf}
	MessageBox MB_OK|MB_ICONEXCLAMATION "Couldn't remove the shared copy of Post73. Nothing changed. Close Post73 if it's running, or choose Everyone on this PC." /SD IDOK
	SetErrorLevel 4
	Quit
FunctionEnd

!ifdef KEEP_UNINSTALLER
	!uninstfinalize 'cp "%1" "${KEEP_UNINSTALLER}"'
!endif

Section
	Call CheckClosed
	${If} $AllUsers = 0
		Call RemoveSharedCopy
	${EndIf}
	SetOutPath "$INSTDIR"
	File /r "${FILES}\*"
!ifdef SIGNED_UNINSTALLER
	!pragma warning disable 6020   ; "WriteUninstaller never used"
	File "/oname=uninstall.exe" "${SIGNED_UNINSTALLER}"
!else
	WriteUninstaller "$INSTDIR\uninstall.exe"
!endif
	CreateShortcut "$SMPROGRAMS\Post73.lnk" "$INSTDIR\post73.exe"
	WriteRegStr SHCTX "${KEY}" "DisplayName" "Post73"
	WriteRegStr SHCTX "${KEY}" "DisplayVersion" "${VERSION}"
	WriteRegStr SHCTX "${KEY}" "DisplayIcon" "$INSTDIR\post73.exe"
	WriteRegStr SHCTX "${KEY}" "Publisher" "Post73"
	WriteRegStr SHCTX "${KEY}" "InstallLocation" "$INSTDIR"
	WriteRegStr SHCTX "${KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
	WriteRegStr SHCTX "${KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
	WriteRegDWORD SHCTX "${KEY}" "NoModify" 1
	WriteRegDWORD SHCTX "${KEY}" "NoRepair" 1
	${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
	IntFmt $0 "0x%08X" $0
	WriteRegDWORD SHCTX "${KEY}" "EstimatedSize" "$0"
	${If} $Token != ""
		WriteRegStr HKLM "${KEY}" "SetupToken" $Token
	${Else}
		Call RemoveUserCopies
	${EndIf}
SectionEnd

Function un.onInit
	StrCpy $AllUsers 0
	ReadRegStr $0 HKLM "${KEY}" "InstallLocation"
	${If} $0 == $INSTDIR
		StrCpy $AllUsers 1
		SetShellVarContext all
		!insertmacro IS_ADMIN $0
		${If} $0 = 0
			StrCpy $1 ""
			${If} ${Silent}
				StrCpy $1 "/S"
			${EndIf}
			ExecShell "runas" "$INSTDIR\uninstall.exe" $1
			Quit
		${EndIf}
	${EndIf}
	ClearErrors
FunctionEnd

; Only what was installed: someone may have chosen a folder with other files.
Section "Uninstall"
	Call un.CheckClosed
	!include "${UNINSTALL_LIST}"
	Delete "$INSTDIR\uninstall.exe"
	RMDir "$INSTDIR"
	Delete "$SMPROGRAMS\Post73.lnk"
	DeleteRegKey SHCTX "${KEY}"
SectionEnd
