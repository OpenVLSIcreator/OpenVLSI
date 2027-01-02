; OpenVLSI's installer for Windows: for the user who runs it, with no administrator. makensis -DVERSION=v0.1.4 -DSTAGE=<folder> -DOUT=<file> openvlsi.nsi
Unicode true
!include MUI2.nsh
!include FileFunc.nsh
Name "OpenVLSI"
OutFile "${OUT}"
InstallDir "$LOCALAPPDATA\Programs\OpenVLSI"
InstallDirRegKey HKCU "Software\OpenVLSI" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma
!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\OpenVLSI"
!define MUI_ICON "openvlsi.ico"
!define MUI_UNICON "openvlsi.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\bin\OpenVLSI.exe"
!insertmacro MUI_PAGE_LICENSE "${STAGE}\LICENSE.txt"
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Section
  ; An update starts this while the app that fetched it ends: its file can be written once it has
  StrCpy $1 0
  ${DoWhile} ${FileExists} "$INSTDIR\bin\OpenVLSI.exe"
    ClearErrors
    FileOpen $0 "$INSTDIR\bin\OpenVLSI.exe" a
    ${IfNot} ${Errors}
      FileClose $0
      ${ExitDo}
    ${EndIf}
    IntOp $1 $1 + 1
    ${If} $1 > 60
      IfSilent +2
      MessageBox MB_OK|MB_ICONEXCLAMATION "OpenVLSI is running. Close it, then start this again."
      SetErrorLevel 2
      Abort
    ${EndIf}
    Sleep 500
  ${Loop}
  ; the last version's own files, and no others: projects are elsewhere (Documents, ~\OpenVLSI)
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\lib"
  RMDir /r "$INSTDIR\eda"
  RMDir /r "$INSTDIR\licenses"
  SetOutPath "$INSTDIR"
  File /r "${STAGE}\*.*"
  WriteUninstaller "$INSTDIR\uninstall.exe"
  CreateShortCut "$SMPROGRAMS\OpenVLSI.lnk" "$INSTDIR\bin\OpenVLSI.exe"
  WriteRegStr HKCU "Software\OpenVLSI" "InstallDir" "$INSTDIR"
  WriteRegStr HKCU "${KEY}" "DisplayName" "OpenVLSI"
  WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VERSION}"
  WriteRegStr HKCU "${KEY}" "Publisher" "OpenVLSI"
  WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\bin\OpenVLSI.exe"
  WriteRegStr HKCU "${KEY}" "URLInfoAbout" "https://github.com/OpenVLSIcreator/OpenVLSI"
  WriteRegStr HKCU "${KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegStr HKCU "${KEY}" "QuietUninstallString" '"$INSTDIR\uninstall.exe" /S'
  WriteRegDWORD HKCU "${KEY}" "NoModify" 1
  WriteRegDWORD HKCU "${KEY}" "NoRepair" 1
  ${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
  WriteRegDWORD HKCU "${KEY}" "EstimatedSize" $0
  ; /RELAUNCH: after an update, the app again
  ${GetParameters} $0
  ClearErrors
  ${GetOptions} $0 "/RELAUNCH" $1
  ${IfNot} ${Errors}
    Exec '"$INSTDIR\bin\OpenVLSI.exe"'
  ${EndIf}
SectionEnd

Section Uninstall
  RMDir /r "$INSTDIR\bin"
  RMDir /r "$INSTDIR\lib"
  RMDir /r "$INSTDIR\eda"
  RMDir /r "$INSTDIR\licenses"
  Delete "$INSTDIR\LICENSE.txt"
  Delete "$INSTDIR\NOTICE.txt"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\OpenVLSI.lnk"
  DeleteRegKey HKCU "${KEY}"
  DeleteRegKey HKCU "Software\OpenVLSI"
SectionEnd
