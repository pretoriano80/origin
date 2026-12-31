; Origin's Windows installer (NSIS 3): for the current user, no administrator prompt, into %LOCALAPPDATA%\Programs\Origin.
; Built by packaging/windows/pack.sh:  makensis -DVERSION=x.y.z -DSRC=<staged folder> -DMANIFEST=<root file list> -DROOT_FILES=<generated include> -DICON=<.ico> -DOUT=<setup.exe>
; A signed build runs it twice, as the uninstaller must be signed before it is packed: -DUNINST_OUT=<file> copies the
; uninstaller out, then -DUNINST_REF=<that file> -DUNINST_SIGNED=<its signed copy> packs the signed one.
; The app's updater runs it as  setup.exe /S /RELAUNCH : silent, and Origin opens again when it is done.
; Shown, it has a Privacy page with "Check for updates automatically", ticked as the app has it (HKCU\Software\<APPID>
; AutoUpdateCheck, which the app writes when Settings > About changes it), else on. Only when the box was changed, or
; with /NOUPDATECHECK (the box then off and greyed), the setup leaves SetAutoUpdateCheck, which the app takes once at
; its next start (src/platform/windows/plat_win.c plat_setup_prefs_load). A silent install changes nothing.
; Settings, sign-in and caches live in %LOCALAPPDATA%\io.github.betterstremio.origin and are never touched by an update.
Unicode true
ManifestDPIAware true
RequestExecutionLevel user
SetCompressor /SOLID lzma
!define APPID "io.github.betterstremio.origin"
!define NAME "Origin"
!define UNKEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\${APPID}"
!include "MUI2.nsh"
!include "FileFunc.nsh"
!include "nsDialogs.nsh"
!include "LogicLib.nsh"
!include "${ROOT_FILES}"
!ifdef UNINST_OUT
  !uninstfinalize 'cp "%1" "${UNINST_OUT}"' = 0
!endif
!ifdef UNINST_SIGNED ; only if the uninstaller made now is the one that was sent to be signed
  !uninstfinalize 'cmp "%1" "${UNINST_REF}" && cp "${UNINST_SIGNED}" "%1"' = 0
!endif

Name "${NAME}"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\${NAME}"
; An update, or a newer setup run by hand, goes where Origin is installed: a copy put elsewhere with /D=<folder> (winget
; --location, for one) was otherwise left behind, its shortcuts still opening the old version, while the new one went to
; the default folder. /D= still wins.
InstallDirRegKey HKCU "${UNKEY}" "InstallLocation"
BrandingText " "
VIProductVersion "${VERSION}.0"
VIAddVersionKey "ProductName" "${NAME}"
VIAddVersionKey "FileDescription" "${NAME} setup"
VIAddVersionKey "FileVersion" "${VERSION}"
VIAddVersionKey "ProductVersion" "${VERSION}"
VIAddVersionKey "LegalCopyright" "GPL-3.0"

!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_FINISHPAGE_RUN "$INSTDIR\Origin.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Open ${NAME}"
Page custom PrivacyPage PrivacyLeave
!insertmacro MUI_PAGE_INSTFILES
!define MUI_PAGE_CUSTOMFUNCTION_SHOW FinishShow ; (the next page macro takes it)
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Var relaunch
Var autoUpd ; the update check: 1 on, 0 off (as the Privacy page shows it)
Var saveUpd ; 1 when this run changed it (the box on the Privacy page, or /NOUPDATECHECK): the section saves it
Var noUpd   ; 1 with /NOUPDATECHECK: off, whatever the box
Var updFail ; 1 when the choice could not be saved: Origin is not opened at the end
Var privBox

Function .onInit
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/RELAUNCH" $1
  StrCpy $relaunch 0
  IfErrors +2
    StrCpy $relaunch 1
  StrCpy $autoUpd 1
  StrCpy $saveUpd 0
  StrCpy $noUpd 0
  StrCpy $updFail 0
  ClearErrors
  ReadRegDWORD $1 HKCU "Software\${APPID}" "SetAutoUpdateCheck" ; a choice the app has not taken yet
  ${If} ${Errors}
    ClearErrors
    ReadRegDWORD $1 HKCU "Software\${APPID}" "AutoUpdateCheck" ; the app's choice
  ${EndIf}
  ${IfNot} ${Errors}
  ${AndIf} $1 == 0
    StrCpy $autoUpd 0
  ${EndIf}
  ClearErrors
  ${GetOptions} $0 "/NOUPDATECHECK" $1
  ${IfNot} ${Errors}
    StrCpy $noUpd 1
    StrCpy $autoUpd 0
    StrCpy $saveUpd 1
  ${EndIf}
FunctionEnd

; what Origin connects to, in short (the whole list: PRIVACY.md in the install folder, and docs/privacy.md online),
; and the one request it makes by itself that has nothing to do with what you use: the update check
Function PrivacyPage
  !insertmacro MUI_HEADER_TEXT "Privacy" "What Origin connects to, and the update check"
  nsDialogs::Create 1018
  Pop $0
  ${If} $0 == error
    Abort
  ${EndIf}
  ${NSD_CreateLabel} 0 0 100% 84u "Origin has no analytics and no telemetry. It uploads nothing to its developer unless you choose Share logs.$\r$\n$\r$\nIt connects to the services you use with it: your Stremio or Nuvio account, the addons you install, and the sites that supply pictures, details and subtitles (TMDB, IMDb, Cinemeta and others). They see your IP address.$\r$\n$\r$\nTo check for updates, Origin asks the project's website on GitHub for the newest version, when it starts and every 6 hours while it is open. GitHub sees your IP address and Origin's version, but nothing about your account or what you watch."
  Pop $0
  ${NSD_CreateCheckbox} 0 90u 100% 12u "&Check for updates automatically (you can change this later in Settings > About)"
  Pop $privBox
  ${If} $autoUpd == 1
    ${NSD_Check} $privBox
  ${EndIf}
  ${If} $noUpd == 1
    EnableWindow $privBox 0 ; /NOUPDATECHECK: off, shown as such
  ${EndIf}
  ${NSD_CreateLink} 0 110u 100% 12u "Everything Origin connects to, and when (also in PRIVACY.md in the install folder)"
  Pop $0
  ${NSD_OnClick} $0 PrivacyLink
  nsDialogs::Show
FunctionEnd
; the choice could not be saved: "Open Origin" unticked and greyed, so no check runs before the user changes it
Function FinishShow
  ${If} $updFail == 1
    SendMessage $mui.FinishPage.Run ${BM_SETCHECK} ${BST_UNCHECKED} 0
    EnableWindow $mui.FinishPage.Run 0
  ${EndIf}
FunctionEnd
Function PrivacyLink
  Pop $0
  ExecShell "open" "https://github.com/betterstremio/origin/blob/main/docs/privacy.md"
FunctionEnd
Function PrivacyLeave
  ${If} $noUpd == 1
    Return
  ${EndIf}
  ${NSD_GetState} $privBox $0
  ${If} $0 == ${BST_CHECKED}
    StrCpy $0 1
  ${Else}
    StrCpy $0 0
  ${EndIf}
  ${If} $0 != $autoUpd ; changed here: saved (left as shown, a choice made in the app meanwhile stands)
    StrCpy $autoUpd $0
    StrCpy $saveUpd 1
  ${EndIf}
FunctionEnd

; Origin still open (an update starts this installer, then the app closes): wait until its files can be replaced
!macro WaitForApp
  StrCpy $2 0
  wait_loop:
    IfFileExists "$INSTDIR\Origin.exe" 0 wait_done
    ClearErrors
    FileOpen $3 "$INSTDIR\Origin.exe" a
    IfErrors 0 wait_open
    IntOp $2 $2 + 1
    IntCmp $2 150 wait_busy
    Sleep 200
    Goto wait_loop
  wait_busy:
    IfSilent 0 +2
      StrCmp $relaunch 1 0 wait_abort ; (an update the app started: somebody is there to answer)
    MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "${NAME} is still open. Close it, then choose Retry." IDRETRY +2
    wait_abort:
      Abort
    StrCpy $2 0
    Goto wait_loop
  wait_open:
    FileClose $3
  wait_done:
!macroend

; Remove files recorded by the previous installer, in addition to the known asset directories.
; A line names a single file in $INSTDIR. Reject separators, drive letters and wildcard characters.
Var rootCleanupFailed
!macro RemoveInstalledRoot keepCurrent
  StrCpy $rootCleanupFailed 0
  IfFileExists "$INSTDIR\installed-root.txt" 0 root_done
  ClearErrors
  FileOpen $4 "$INSTDIR\installed-root.txt" r
  IfErrors root_open_failed
  root_read:
    ClearErrors
    FileRead $4 $3
    IfErrors root_close
    StrLen $6 $3
    IntCmp $6 257 root_trim root_trim root_incomplete
  root_trim:
    StrCpy $5 $3 1 -1
    StrCmp $5 "$\n" 0 +2
      StrCpy $3 $3 -1
    StrCpy $5 $3 1 -1
    StrCmp $5 "$\r" 0 +2
      StrCpy $3 $3 -1
    StrCpy $5 $3 1 -1
    StrCmp $5 "." root_read
    StrCmp $3 "" root_read
    StrCmp $3 "Uninstall.exe" root_read
    StrCmp $3 "installed-root.txt" root_read
    StrCmp $3 "installed-root.next" root_read
    StrLen $6 $3
    System::Call 'shlwapi::StrSpnW(w r3, w "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-") i.r5'
    StrCmp $5 $6 0 root_read
    !if ${keepCurrent} = 1
      !insertmacro SkipCurrentRootFile $3 root_read
    !endif
    ClearErrors
    Delete "$INSTDIR\$3"
    IfErrors 0 root_read
    IfFileExists "$INSTDIR\$3" 0 root_read
    !if ${keepCurrent} = 1
      ClearErrors
      FileWrite $8 "$3$\r$\n"
      IfErrors root_incomplete
    !else
      StrCpy $rootCleanupFailed 1
    !endif
    Goto root_read
  root_incomplete:
    StrCpy $rootCleanupFailed 1
  root_close:
    FileClose $4
    Goto root_done
  root_open_failed:
    StrCpy $rootCleanupFailed 1
  root_done:
!macroend

Section "${NAME}"
  SetOutPath "$INSTDIR"
  !insertmacro WaitForApp
  RMDir /r "$INSTDIR\assets"
  RMDir /r "$INSTDIR\licenses"
  RMDir /r "$INSTDIR\fallback"
  ClearErrors
  File /r "${SRC}/*"
  IfErrors install_files_failed
  ClearErrors
  File /oname=installed-root.next "${MANIFEST}"
  IfErrors install_files_failed
  FileOpen $8 "$INSTDIR\installed-root.next" a
  IfErrors install_files_failed
  FileSeek $8 0 END
  !insertmacro RemoveInstalledRoot 1
  FileClose $8
  StrCmp $rootCleanupFailed 1 install_files_failed
  ; Publish the new list only when it also contains each obsolete file that could not be deleted.
  System::Call 'kernel32::MoveFileExW(w "$INSTDIR\installed-root.next", w "$INSTDIR\installed-root.txt", i 9) i.r7'
  StrCmp $7 0 install_files_failed
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\tv.stremioorigin.app"   ; the old app id: one entry in Installed apps
  CreateShortCut "$SMPROGRAMS\${NAME}.lnk" "$INSTDIR\Origin.exe"
  IfSilent +2
    CreateShortCut "$DESKTOP\${NAME}.lnk" "$INSTDIR\Origin.exe"
  WriteRegStr HKCU "${UNKEY}" "DisplayName" "${NAME}"
  WriteRegStr HKCU "${UNKEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${UNKEY}" "DisplayIcon" "$INSTDIR\Origin.exe"
  WriteRegStr HKCU "${UNKEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNKEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNKEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegStr HKCU "${UNKEY}" "URLInfoAbout" "https://github.com/betterstremio/origin"
  WriteRegDWORD HKCU "${UNKEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNKEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  IntFmt $0 "0x%08X" $0
  WriteRegDWORD HKCU "${UNKEY}" "EstimatedSize" "$0"
  ${If} $noUpd == 1
    StrCpy $autoUpd 0
  ${EndIf}
  ${If} $saveUpd == 1 ; before Origin opens, so its first start already follows the choice
    ClearErrors
    WriteRegDWORD HKCU "Software\${APPID}" "SetAutoUpdateCheck" $autoUpd
    ${If} ${Errors}
      StrCpy $updFail 1
      SetErrorLevel 2
      StrCpy $relaunch 0
      IfSilent +2
        MessageBox MB_OK|MB_ICONEXCLAMATION "${NAME} could not save your choice for the update check. Open ${NAME} and change it in Settings > About."
    ${EndIf}
  ${EndIf}
  StrCmp $relaunch 1 0 +2
    Exec '"$INSTDIR\Origin.exe"'
  Goto install_done
  install_files_failed:
    SetErrorLevel 1
    StrCmp $relaunch 1 0 +2 ; the app closed for this update and does not come back: say so, also in a silent setup
      MessageBox MB_OK|MB_ICONEXCLAMATION "The update of ${NAME} did not finish, and ${NAME} may not start. Download the setup from github.com/betterstremio/origin/releases and run it."
    Abort
  install_done:
SectionEnd

; only what the installer put here (never a whole folder it did not make)
Section "Uninstall"
  !insertmacro WaitForApp
  !insertmacro RemoveInstalledRoot 0
  StrCmp $rootCleanupFailed 1 un_files_failed
  Delete "$INSTDIR\installed-root.txt"
  Delete "$INSTDIR\installed-root.next"
  Delete "$INSTDIR\Origin.exe"
  Delete "$INSTDIR\libEGL.dll"
  Delete "$INSTDIR\libGLESv2.dll"
  Delete "$INSTDIR\libmpv-2.dll"
  Delete "$INSTDIR\libsbengine.dll"
  Delete "$INSTDIR\libseekpreview.dll"
  Delete "$INSTDIR\fallback\vulkan-1.dll"
  RMDir "$INSTDIR\fallback"
  Delete "$INSTDIR\appinfo.json"
  Delete "$INSTDIR\PRIVACY.md"
  RMDir /r "$INSTDIR\assets"
  RMDir /r "$INSTDIR\licenses"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\${NAME}.lnk"
  Delete "$DESKTOP\${NAME}.lnk"
  DeleteRegKey HKCU "${UNKEY}"
  IfSilent un_done
  MessageBox MB_YESNO|MB_DEFBUTTON2 "Also remove your settings, sign-in and caches from this PC?" IDNO un_done
    RMDir /r "$LOCALAPPDATA\${APPID}"
    DeleteRegKey HKCU "Software\${APPID}" ; the choices the setup showed (the update check)
  Goto un_done
  un_files_failed:
    SetErrorLevel 1
    Abort
  un_done:
SectionEnd
