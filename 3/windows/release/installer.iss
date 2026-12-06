; Included from the generated build/release/installer-entry.iss.
; VtrPonPayloadDir, VtrPonOutputDir, agreement files and version.iss are defined there.

[Setup]
#ifdef VtrPonSign
; VidDeck 1.35.0: Inno Setup signs the setup EXE and the uninstaller.
SignTool=viddeck
SignedUninstaller=yes
#endif
AppId={{8E05C6BE-1C2A-4DD1-BE76-2175C5331467}
AppName=VidDeck
AppVersion={#VtrPonVersion}
AppPublisher=Fukuoka Shimin Hall Service, Inc.
DefaultDirName={localappdata}\Programs\VidDeck
DefaultGroupName=VidDeck
UninstallDisplayName=VidDeck
UninstallDisplayIcon={app}\viddeck.exe
SetupIconFile={#VtrPonSetupIcon}
LicenseFile={#VtrPonAgreementEn}
PrivilegesRequired=lowest
ArchitecturesAllowed=x64os
ArchitecturesInstallIn64BitMode=x64os
MinVersion=10.0.22000
UsePreviousAppDir=yes
DisableProgramGroupPage=yes
WizardStyle=modern
LanguageDetectionMethod=uilanguage
UsePreviousLanguage=no
ShowLanguageDialog=no
CloseApplications=yes
RestartApplications=no
ChangesEnvironment=no
OutputDir={#VtrPonOutputDir}
OutputBaseFilename={#VtrPonInstallerBaseName}
VersionInfoVersion={#VtrPonWindowsVersion}
VersionInfoProductVersion={#VtrPonWindowsVersion}
VersionInfoTextVersion={#VtrPonVersion}
VersionInfoProductTextVersion={#VtrPonVersion}
Compression=lzma2
SolidCompression=yes

[Languages]
Name: "en"; MessagesFile: "compiler:Default.isl"; LicenseFile: "{#VtrPonAgreementEn}"
Name: "ja"; MessagesFile: "compiler:Languages\Japanese.isl"; LicenseFile: "{#VtrPonAgreementJa}"

[Messages]
en.WizardLicense=License
ja.WizardLicense=ライセンス
en.LicenseLabel3=Read the license terms. You must agree to continue.
ja.LicenseLabel3=ライセンス条件をお読みください。続行するには同意が必要です。
en.LicenseAccepted=I &agree to the license terms
ja.LicenseAccepted=ライセンス条件に同意する(&A)

[CustomMessages]
en.SilentRequiresConsent=Interactive setup is required to accept the license terms.
ja.SilentRequiresConsent=ライセンス条件への同意が必要なため、画面を表示してインストールしてください。
en.DesktopShortcut=Add a desktop shortcut
ja.DesktopShortcut=デスクトップにショートカットを追加

; These are installer-owned runtime trees. Clearing them before replacement
; prevents a removed plug-in from surviving an update or downgrade.
[InstallDelete]
Type: filesandordirs; Name: "{app}\gstreamer"
; VidDeck: the bundled add-on packages of this version only (installed add-ons stay).
Type: filesandordirs; Name: "{app}\addon-packages"
Type: filesandordirs; Name: "{app}\generic"
Type: filesandordirs; Name: "{app}\iconengines"
Type: filesandordirs; Name: "{app}\imageformats"
Type: filesandordirs; Name: "{app}\networkinformation"
Type: filesandordirs; Name: "{app}\platforms"
Type: filesandordirs; Name: "{app}\styles"
Type: filesandordirs; Name: "{app}\tls"
; VidDeck 1.22.0: files with the old VTR-PON names. The add-ons with the old
; IDs cannot be loaded any more; install the bundled viddeck-* add-ons again.
Type: files; Name: "{app}\vtr-pon-*.exe"
Type: files; Name: "{app}\vtr-pon-distribution.txt"
; VidDeck 1.28.0 removed the return monitor (its helper program).
Type: files; Name: "{app}\viddeck-operator-monitor.exe"
Type: files; Name: "{app}\network-video-addons\viddeck-network-video-addon.dll"
; VidDeck 1.29.0 removed ATEM, DeckLink and the virtual camera. The camera is
; unregistered first (RetireVirtualCamera); then its files go.
Type: filesandordirs; Name: "{app}\virtual-camera"
Type: filesandordirs; Name: "{app}\switcher-addons"
Type: filesandordirs; Name: "{app}\decklink-addons"

[Files]
Source: "{#VtrPonPayloadDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\VidDeck\VidDeck"; Filename: "{app}\viddeck.exe"; IconFilename: "{app}\viddeck.exe"
; VidDeck 1.23.1: an English setup links the English translation of the license guide.
Name: "{autoprograms}\VidDeck\Licenses and source code"; Filename: "{app}\LICENSE\README.en.html"; Languages: en
Name: "{autoprograms}\VidDeck\Licenses and source code"; Filename: "{app}\LICENSE\README.html"; Languages: ja
Name: "{autoprograms}\VidDeck\VidDeck User Manual"; Filename: "{app}\manual\VidDeck-Manual.pdf"

[UninstallDelete]
Type: files; Name: "{userdesktop}\VidDeck.lnk"

[Code]
var
  DesktopShortcutCheckBox: TNewCheckBox;

procedure InitializeWizard;
begin
  DesktopShortcutCheckBox := TNewCheckBox.Create(WizardForm);
  DesktopShortcutCheckBox.Parent := WizardForm.FinishedPage;
  DesktopShortcutCheckBox.Caption := CustomMessage('DesktopShortcut');
  DesktopShortcutCheckBox.Checked := True;
  DesktopShortcutCheckBox.Height := ScaleY(24);
end;

procedure CurPageChanged(CurPageID: Integer);
begin
  if CurPageID = wpFinished then
  begin
    DesktopShortcutCheckBox.Left := WizardForm.FinishedLabel.Left;
    DesktopShortcutCheckBox.Top := WizardForm.FinishedLabel.Top +
      WizardForm.FinishedLabel.Height + ScaleY(16);
    DesktopShortcutCheckBox.Width := WizardForm.FinishedLabel.Width;
  end;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if (CurPageID = wpFinished) and DesktopShortcutCheckBox.Checked then
    CreateShellLink(ExpandConstant('{userdesktop}\VidDeck.lnk'), 'VidDeck',
      ExpandConstant('{app}\viddeck.exe'), '', ExpandConstant('{app}'),
      ExpandConstant('{app}\viddeck.exe'), 0, SW_SHOWNORMAL);
end;

function InitializeSetup: Boolean;
begin
  Result := not WizardSilent;
  if not Result then
    MsgBox(CustomMessage('SilentRequiresConsent'), mbError, MB_OK);
end;

// VidDeck 1.29.0: the virtual camera was removed. An update from an older
// version unregisters it once with the script that version installed, before
// [InstallDelete] removes the folder. Best effort: a failure is only logged.
procedure RetireVirtualCamera;
var
  Script: String;
  ResultCode: Integer;
  Started: Boolean;
begin
  Script := ExpandConstant('{app}\virtual-camera\install.ps1');
  if not FileExists(Script) then Exit;
  ResultCode := -1;
  Started := ShellExec('runas', ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'),
      '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + Script +
      '" -Action Uninstall -UserAccount "' + GetEnv('USERDOMAIN') + '\' + GetEnv('USERNAME') + '"',
      '', SW_HIDE, ewWaitUntilTerminated, ResultCode);
  Log('Retired virtual camera: started=' + IntToStr(Ord(Started)) + ' result=' + IntToStr(ResultCode));
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssInstall then
    RetireVirtualCamera;
end;
