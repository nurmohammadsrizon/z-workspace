Unicode True
!include "MUI2.nsh"

!define APP_NAME "Z Workspace Development"
!define APP_VERSION "2.079"
!define UNINSTALL_KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\Z Workspace Development"

Name "${APP_NAME} ${APP_VERSION}"
OutFile "dist-dev\z-workspace-dev-setup-win64.exe"
InstallDir "$PROGRAMFILES64\Z Workspace Development"
InstallDirRegKey HKLM "${UNINSTALL_KEY}" "InstallLocation"
RequestExecutionLevel admin
SetCompressor /SOLID lzma

!define MUI_ABORTWARNING
!define MUI_ICON "assets\zworkspace.ico"
!define MUI_UNICON "assets\zworkspace.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\zworkspace.exe"
!insertmacro MUI_PAGE_WELCOME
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
    WriteUninstaller "$INSTDIR\Uninstall.exe"

    CreateDirectory "$SMPROGRAMS\Z Workspace Development"
    CreateShortcut "$SMPROGRAMS\Z Workspace Development\Z Workspace Development.lnk" "$INSTDIR\zworkspace.exe"
    CreateShortcut "$DESKTOP\Z Workspace Development.lnk" "$INSTDIR\zworkspace.exe"

    WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayName" "${APP_NAME}"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "DisplayVersion" "${APP_VERSION}"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "Publisher" "Z Workspace"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "InstallLocation" "$INSTDIR"
    WriteRegStr HKLM "${UNINSTALL_KEY}" "UninstallString" "$\"$INSTDIR\Uninstall.exe$\""
    WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoModify" 1
    WriteRegDWORD HKLM "${UNINSTALL_KEY}" "NoRepair" 1
SectionEnd

Section "Uninstall"
    SetShellVarContext all
    Delete "$SMPROGRAMS\Z Workspace Development\Z Workspace Development.lnk"
    RMDir "$SMPROGRAMS\Z Workspace Development"
    Delete "$DESKTOP\Z Workspace Development.lnk"
    Delete "$INSTDIR\Uninstall.exe"
    RMDir /r "$INSTDIR"
    DeleteRegKey HKLM "${UNINSTALL_KEY}"
SectionEnd
