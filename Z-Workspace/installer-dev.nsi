Unicode True
!include "MUI2.nsh"

!define APP_NAME "Z Code Development"
!define APP_VERSION "2.079"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Z Code Development"

Name "${APP_NAME} ${APP_VERSION}"
OutFile "dist-dev\z-code-dev-setup-win64.exe"
InstallDir "$PROGRAMFILES64\Z Code Development"
InstallDirRegKey HKLM "${UNINSTALL_KEY}" "InstallLocation"
RequestExecutionLevel admin
SetCompressor /SOLID lzma

!define MUI_ABORTWARNING
!define MUI_ICON "assets\zcode.ico"
!define MUI_UNICON "assets\zcode.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\zcode.exe"
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_LICENSE "LICENSE.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section "Install"
    SetShellVarContext all
    SetOutPath "$INSTDIR"
    File /r "build-windows-dev\package\*"

    IfFileExists "$INSTDIR\vc_redist.x64.exe" install_vcredist vcredist_done
install_vcredist:
    DetailPrint "Installing the Microsoft Visual C++ runtime..."
    ExecWait '"$INSTDIR\vc_redist.x64.exe" /install /quiet /norestart' $R0
    StrCmp $R0 0 vcredist_ok
    StrCmp $R0 1638 vcredist_ok
    StrCmp $R0 3010 vcredist_ok
    MessageBox MB_ICONSTOP|MB_OK "The Microsoft Visual C++ runtime could not be installed (exit code $R0)."
    Abort
vcredist_ok:
    Delete "$INSTDIR\vc_redist.x64.exe"
    Goto vcredist_done
vcredist_done:
    WriteUninstaller "$INSTDIR\Uninstall.exe"

    CreateDirectory "$SMPROGRAMS\Z Code Development"
    CreateShortcut "$SMPROGRAMS\Z Code Development\Z Code Development.lnk" "$INSTDIR\zcode.exe"
    CreateShortcut "$DESKTOP\Z Code Development.lnk" "$INSTDIR\zcode.exe"

    WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayName" "${APP_NAME}"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayVersion" "${APP_VERSION}"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "Publisher" "Nur Mohammad Srizon"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "UninstallString" "$\"$INSTDIR\Uninstall.exe$\""
    WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
    SetShellVarContext all
    Delete "$SMPROGRAMS\Z Code Development\Z Code Development.lnk"
    RMDir "$SMPROGRAMS\Z Code Development"
    Delete "$DESKTOP\Z Code Development.lnk"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir /r "$INSTDIR"
    DeleteRegKey HKLM "${UNINSTALL_KEY}"
SectionEnd
