; Antigravity Quick Switcher — Windows 11 Per-User Installer (NSIS)
; No Administrator privileges required (installs to %LOCALAPPDATA%\Programs)
; Gracefully closes any running instance without blind force-killing mid-switch.
; Preserves all user profiles, backups, checkpoints, and history in %APPDATA% on upgrade & uninstall.

Unicode True
!include "MUI2.nsh"
!include "LogicLib.nsh"

!ifndef APP_VERSION
  !define APP_VERSION "1.0.0"
!endif
!define APP_NAME "Antigravity Quick Switcher ${APP_VERSION}"
!define APP_EXE "AntigravityQuickSwitcher.exe"
!define APP_PUBLISHER "Antigravity Quick Switcher"
!define UNINST_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\AntigravityQuickSwitcher3"

VIProductVersion "${APP_VERSION}.0"
VIAddVersionKey "ProductName" "Antigravity Quick Switcher"
VIAddVersionKey "CompanyName" "${APP_PUBLISHER}"
VIAddVersionKey "FileDescription" "Antigravity Quick Switcher Windows Installer"
VIAddVersionKey "FileVersion" "${APP_VERSION}.0"
VIAddVersionKey "ProductVersion" "${APP_VERSION}"
VIAddVersionKey "LegalCopyright" "MIT License"

Name "${APP_NAME}"
OutFile "../build/AntigravityQuickSwitcher-${APP_VERSION}-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\Antigravity Quick Switcher"
InstallDirRegKey HKCU "Software\AntigravityQuickSwitcher3" "InstallDir"
RequestExecutionLevel user

!define MUI_ABORTWARNING
!define MUI_ICON "../assets/app.ico"
!define MUI_UNICON "../assets/app.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\${APP_EXE}"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Farsi"

Function .onInit
  ${IfNot} ${Silent}
    !insertmacro MUI_LANGDLL_DISPLAY
  ${EndIf}
FunctionEnd

Function WaitGracefulClose
  nsExec::ExecToLog '"$SYSDIR\taskkill.exe" /IM "${APP_EXE}"'
  StrCpy $0 0
  ${DoWhile} $0 < 10
    nsExec::ExecToStack '"$SYSDIR\cmd.exe" /C tasklist /FI "IMAGENAME eq ${APP_EXE}" /NH | find /I "${APP_EXE}" >nul'
    Pop $1
    Pop $2
    ${If} $1 != 0
      Return
    ${EndIf}
    Sleep 500
    IntOp $0 $0 + 1
  ${Loop}
  ${If} ${Silent}
    Abort "Antigravity Quick Switcher is still running; please close it before installing."
  ${Else}
    MessageBox MB_OK|MB_ICONEXCLAMATION "Antigravity Quick Switcher is still running. Please close it cleanly and re-run setup."
    Abort
  ${EndIf}
FunctionEnd

Function un.WaitGracefulClose
  nsExec::ExecToLog '"$SYSDIR\taskkill.exe" /IM "${APP_EXE}"'
  StrCpy $0 0
  ${DoWhile} $0 < 10
    nsExec::ExecToStack '"$SYSDIR\cmd.exe" /C tasklist /FI "IMAGENAME eq ${APP_EXE}" /NH | find /I "${APP_EXE}" >nul'
    Pop $1
    Pop $2
    ${If} $1 != 0
      Return
    ${EndIf}
    Sleep 500
    IntOp $0 $0 + 1
  ${Loop}
  ${If} ${Silent}
    Abort "Antigravity Quick Switcher is still running; please close it before uninstalling."
  ${Else}
    MessageBox MB_OK|MB_ICONEXCLAMATION "Antigravity Quick Switcher is still running. Please close it cleanly and re-run uninstall."
    Abort
  ${EndIf}
FunctionEnd

Section "Antigravity Quick Switcher (Required)" SecMain
  SectionIn RO
  Call WaitGracefulClose

  SetOutPath "$INSTDIR"
  File "../build/${APP_EXE}"
  File "../README.md"
  File "../README.en.md"
  File "../docs/CHANGELOG.md"
  File "../SECURITY.md"
  File "../LICENSE"
  File "../docs/BACKUP_AND_RECOVERY.md"

  WriteUninstaller "$INSTDIR\Uninstall.exe"

  ; Clean up older Start Menu shortcuts while keeping user data in %APPDATA% untouched
  Delete "$SMPROGRAMS\Antigravity Quick Switcher\Antigravity Quick Switcher 0.1.0.lnk"
  Delete "$SMPROGRAMS\Antigravity Quick Switcher\Antigravity Quick Switcher 1.6.0.lnk"
  Delete "$SMPROGRAMS\Antigravity Quick Switcher\Antigravity Quick Switcher 1.6.1.lnk"
  Delete "$SMPROGRAMS\Antigravity Quick Switcher\Antigravity Quick Switcher 1.6.2.lnk"
  Delete "$SMPROGRAMS\Antigravity Quick Switcher\Antigravity Quick Switcher 1.6.3.lnk"

  CreateDirectory "$SMPROGRAMS\Antigravity Quick Switcher"
  CreateShortcut "$SMPROGRAMS\Antigravity Quick Switcher\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0
  CreateShortcut "$SMPROGRAMS\Antigravity Quick Switcher\Uninstall.lnk" "$INSTDIR\Uninstall.exe"

  ; Per-User Uninstall Registration (HKCU — no admin required)
  WriteRegStr HKCU "Software\AntigravityQuickSwitcher3" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayName" "${APP_NAME}"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayVersion" "${APP_VERSION}"
  WriteRegStr HKCU "${UNINST_KEY}" "Publisher" "${APP_PUBLISHER}"
  WriteRegStr HKCU "${UNINST_KEY}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UNINST_KEY}" "DisplayIcon" "$INSTDIR\${APP_EXE}"
  WriteRegStr HKCU "${UNINST_KEY}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UNINST_KEY}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${UNINST_KEY}" "NoRepair" 1

  ; Bundle VSIX inside install directory and register via Antigravity IDE CLI (both variants)
  File "../build/AntigravityQuickSwitcher-Companion-${APP_VERSION}.vsix"
  ${If} ${FileExists} "$LOCALAPPDATA\Programs\Antigravity IDE\bin\antigravity-ide.cmd"
    nsExec::ExecToLog '"$SYSDIR\cmd.exe" /C ""$LOCALAPPDATA\Programs\Antigravity IDE\bin\antigravity-ide.cmd" --install-extension "$INSTDIR\AntigravityQuickSwitcher-Companion-${APP_VERSION}.vsix" --force"'
    Pop $2
    DetailPrint "VSIX install (antigravity-ide.cmd) exit code: $2"
  ${EndIf}
  ${If} ${FileExists} "$LOCALAPPDATA\Programs\Antigravity IDE\bin\antigravity.cmd"
    nsExec::ExecToLog '"$SYSDIR\cmd.exe" /C ""$LOCALAPPDATA\Programs\Antigravity IDE\bin\antigravity.cmd" --install-extension "$INSTDIR\AntigravityQuickSwitcher-Companion-${APP_VERSION}.vsix" --force"'
    Pop $2
    DetailPrint "VSIX install (antigravity.cmd) exit code: $2"
  ${EndIf}
SectionEnd

Section "Desktop Shortcut" SecDesktop
  Delete "$DESKTOP\Antigravity Quick Switcher 2.2.3.lnk"
  Delete "$DESKTOP\Antigravity Quick Switcher.lnk"
  CreateShortcut "$DESKTOP\Antigravity Quick Switcher.lnk" "$INSTDIR\${APP_EXE}" "" "$INSTDIR\${APP_EXE}" 0
SectionEnd

Section "Uninstall"
  Call un.WaitGracefulClose

  ; Removes application binaries and docs only; preserves user profiles & backups in %APPDATA%
  Delete "$INSTDIR\${APP_EXE}"
  Delete "$INSTDIR\README.md"
  Delete "$INSTDIR\README.en.md"
  Delete "$INSTDIR\CHANGELOG.md"
  Delete "$INSTDIR\SECURITY.md"
  Delete "$INSTDIR\LICENSE"
  Delete "$INSTDIR\BACKUP_AND_RECOVERY.md"
  Delete "$INSTDIR\AntigravityQuickSwitcher-Companion-${APP_VERSION}.vsix"

  Delete "$DESKTOP\Antigravity Quick Switcher.lnk"
  Delete "$DESKTOP\Antigravity Quick Switcher ${APP_VERSION}.lnk"
  Delete "$SMPROGRAMS\Antigravity Quick Switcher\${APP_NAME}.lnk"
  Delete "$SMPROGRAMS\Antigravity Quick Switcher\Uninstall.lnk"
  RMDir "$SMPROGRAMS\Antigravity Quick Switcher"

  ; Symmetrical VSIX uninstall across both Antigravity IDE CLI variants
  ${If} ${FileExists} "$LOCALAPPDATA\Programs\Antigravity IDE\bin\antigravity-ide.cmd"
    nsExec::ExecToLog '"$SYSDIR\cmd.exe" /C ""$LOCALAPPDATA\Programs\Antigravity IDE\bin\antigravity-ide.cmd" --uninstall-extension antigravity-quick-switcher.antigravity-quick-switcher-companion"'
    Pop $2
    DetailPrint "VSIX uninstall (antigravity-ide.cmd) exit code: $2"
  ${EndIf}
  ${If} ${FileExists} "$LOCALAPPDATA\Programs\Antigravity IDE\bin\antigravity.cmd"
    nsExec::ExecToLog '"$SYSDIR\cmd.exe" /C ""$LOCALAPPDATA\Programs\Antigravity IDE\bin\antigravity.cmd" --uninstall-extension antigravity-quick-switcher.antigravity-quick-switcher-companion"'
    Pop $2
    DetailPrint "VSIX uninstall (antigravity.cmd) exit code: $2"
  ${EndIf}
  RMDir /r "$PROFILE\.antigravity\extensions\antigravity-quick-switcher.antigravity-quick-switcher-companion-${APP_VERSION}"

  ; Only remove Uninstall.exe and Uninstall registry keys if main binary was actually deleted
  ${If} ${FileExists} "$INSTDIR\${APP_EXE}"
    DetailPrint "Main executable could not be removed; preserving Uninstall registration."
  ${Else}
    Delete "$INSTDIR\Uninstall.exe"
    RMDir "$INSTDIR"
    DeleteRegKey HKCU "${UNINST_KEY}"
    DeleteRegKey HKCU "Software\AntigravityQuickSwitcher3"
  ${EndIf}
SectionEnd
