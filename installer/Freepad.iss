; Freepad installer (Inno Setup). Built by build.ps1 -Installer:
;   ISCC.exe /DAppVersion=3.0.0 installer\Freepad.iss
; Installs per-user by default (no admin prompt) into %LOCALAPPDATA%\Programs\Freepad.

#ifndef AppVersion
  #define AppVersion "3.0.0"
#endif
#define AppName "Freepad"
#define AppExe "Freepad.exe"
#define SrcDir "..\dist\Freepad"

[Setup]
AppId={{B5D0C2E7-6B3A-4F0D-8C55-1E6A9D7F4C21}
AppName={#AppName}
AppVersion={#AppVersion}
AppVerName={#AppName} {#AppVersion}
AppPublisher=Freepad
AppComments=Notes, code and whiteboards in one small window
VersionInfoVersion={#AppVersion}
VersionInfoProductName={#AppName}
VersionInfoDescription={#AppName} Setup
DefaultDirName={autopf}\{#AppName}
DefaultGroupName={#AppName}
DisableProgramGroupPage=yes
DisableDirPage=auto
PrivilegesRequired=lowest
PrivilegesRequiredOverridesAllowed=dialog commandline
UsePreviousPrivileges=yes
OutputDir=..\releases
OutputBaseFilename=Freepad-Setup-{#AppVersion}
SetupIconFile=..\assets\freepad.ico
UninstallDisplayIcon={app}\{#AppExe}
UninstallDisplayName={#AppName}
WizardStyle=modern
Compression=lzma2/max
SolidCompression=yes
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
MinVersion=10.0
ChangesAssociations=yes
CloseApplications=yes
RestartApplications=no
ShowLanguageDialog=auto

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"
Name: "spanish"; MessagesFile: "compiler:Languages\Spanish.isl"
Name: "french"; MessagesFile: "compiler:Languages\French.isl"
Name: "german"; MessagesFile: "compiler:Languages\German.isl"

[Tasks]
Name: "openwith"; Description: "Add Freepad to the ""Open with"" menu for text and code files"; GroupDescription: "Windows integration:"
Name: "folders"; Description: "Add ""Open with Freepad"" to the menu of folders"; GroupDescription: "Windows integration:"; Flags: unchecked
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"

[InstallDelete]
; earlier versions had other names
Type: files; Name: "{app}\EGFreepad.exe"
Type: files; Name: "{app}\EGNotepad.exe"
Type: files; Name: "{autoprograms}\EG Freepad.lnk"
Type: files; Name: "{autoprograms}\EG Notepad.lnk"
Type: files; Name: "{autodesktop}\EG Freepad.lnk"
Type: files; Name: "{autodesktop}\EG Notepad.lnk"

[Files]
Source: "{#SrcDir}\*"; DestDir: "{app}"; Flags: ignoreversion recursesubdirs createallsubdirs

[Icons]
Name: "{autoprograms}\{#AppName}"; Filename: "{app}\{#AppExe}"; Comment: "Notes, code and whiteboards"
Name: "{autodesktop}\{#AppName}"; Filename: "{app}\{#AppExe}"; Tasks: desktopicon

[Registry]
Root: HKA; Subkey: "Software\Classes\EGFreepad.Board"; Flags: deletekey dontcreatekey
Root: HKA; Subkey: "Software\Classes\EGFreepad.Text"; Flags: deletekey dontcreatekey
Root: HKA; Subkey: "Software\Classes\Applications\EGFreepad.exe"; Flags: deletekey dontcreatekey
Root: HKA; Subkey: "Software\Classes\Directory\shell\EGFreepad"; Flags: deletekey dontcreatekey
Root: HKA; Subkey: "Software\Classes\EGNotepad.Board"; Flags: deletekey dontcreatekey
Root: HKA; Subkey: "Software\Classes\EGNotepad.Text"; Flags: deletekey dontcreatekey
Root: HKA; Subkey: "Software\Classes\Applications\EGNotepad.exe"; Flags: deletekey dontcreatekey
Root: HKA; Subkey: "Software\Classes\Directory\shell\EGNotepad"; Flags: deletekey dontcreatekey
; whiteboards open in Freepad
Root: HKA; Subkey: "Software\Classes\.freepad"; ValueType: string; ValueData: "Freepad.Board"; Flags: uninsdeletevalue
; what earlier versions called them
Root: HKA; Subkey: "Software\Classes\.egboard"; ValueType: string; ValueData: "Freepad.Board"; Flags: uninsdeletevalue
Root: HKA; Subkey: "Software\Classes\Freepad.Board"; ValueType: string; ValueData: "Freepad whiteboard"; Flags: uninsdeletekey
Root: HKA; Subkey: "Software\Classes\Freepad.Board\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},0"
Root: HKA; Subkey: "Software\Classes\Freepad.Board\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""
; "Open with" for everything else; Windows keeps the defaults as they are
; "Open with Freepad" for folders
Root: HKA; Subkey: "Software\Classes\Directory\shell\Freepad"; ValueType: string; ValueData: "Open with Freepad"; Flags: uninsdeletekey; Tasks: folders
Root: HKA; Subkey: "Software\Classes\Directory\shell\Freepad"; ValueType: string; ValueName: "Icon"; ValueData: "{app}\{#AppExe},0"; Tasks: folders
Root: HKA; Subkey: "Software\Classes\Directory\shell\Freepad\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: folders
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}"; ValueType: string; ValueName: "FriendlyAppName"; ValueData: "{#AppName}"; Flags: uninsdeletekey; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\Applications\{#AppExe}\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\Freepad.Text"; ValueType: string; ValueData: "Text document"; Flags: uninsdeletekey; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\Freepad.Text\DefaultIcon"; ValueType: string; ValueData: "{app}\{#AppExe},0"; Tasks: openwith
Root: HKA; Subkey: "Software\Classes\Freepad.Text\shell\open\command"; ValueType: string; ValueData: """{app}\{#AppExe}"" ""%1"""; Tasks: openwith
#define Ext(str e) 'Root: HKA; Subkey: "Software\Classes\.' + e + '\OpenWithProgids"; ValueType: string; ValueName: "Freepad.Text"; ValueData: ""; Flags: uninsdeletevalue; Tasks: openwith'
#emit Ext("txt")
#emit Ext("log")
#emit Ext("md")
#emit Ext("ini")
#emit Ext("cfg")
#emit Ext("json")
#emit Ext("xml")
#emit Ext("yaml")
#emit Ext("yml")
#emit Ext("toml")
#emit Ext("csv")
#emit Ext("pdf")
#emit Ext("html")
#emit Ext("css")
#emit Ext("js")
#emit Ext("ts")
#emit Ext("py")
#emit Ext("pyw")
#emit Ext("c")
#emit Ext("h")
#emit Ext("cpp")
#emit Ext("hpp")
#emit Ext("cs")
#emit Ext("java")
#emit Ext("rs")
#emit Ext("go")
#emit Ext("lua")
#emit Ext("php")
#emit Ext("rb")
#emit Ext("sql")
#emit Ext("ps1")
#emit Ext("bat")
#emit Ext("cmd")
#emit Ext("sh")
#emit Ext("tsx")
#emit Ext("jsx")
#emit Ext("vue")
#emit Ext("svelte")
#emit Ext("kt")
#emit Ext("swift")
#emit Ext("dart")
#emit Ext("zig")
#emit Ext("nim")
#emit Ext("ex")
#emit Ext("exs")
#emit Ext("erl")
#emit Ext("hs")
#emit Ext("ml")
#emit Ext("fs")
#emit Ext("clj")
#emit Ext("scala")
#emit Ext("jl")
#emit Ext("r")
#emit Ext("pl")
#emit Ext("lisp")
#emit Ext("scm")
#emit Ext("asm")
#emit Ext("f90")
#emit Ext("ada")
#emit Ext("pas")
#emit Ext("vb")
#emit Ext("vbs")
#emit Ext("d")
#emit Ext("gd")
#emit Ext("glsl")
#emit Ext("hlsl")
#emit Ext("proto")
#emit Ext("graphql")
#emit Ext("tf")
#emit Ext("cmake")
#emit Ext("gradle")
#emit Ext("diff")
#emit Ext("patch")
#emit Ext("tex")
#emit Ext("scss")
#emit Ext("less")
#emit Ext("sass")
#emit Ext("jsonc")
#emit Ext("env")
#emit Ext("properties")
#emit Ext("conf")
#emit Ext("reg")

[Run]
Filename: "{app}\{#AppExe}"; Description: "{cm:LaunchProgram,{#AppName}}"; Flags: nowait postinstall skipifsilent
; Freepad updating itself opens again, with what was open if it keeps that
Filename: "{app}\{#AppExe}"; Parameters: "{code:ReopenWith}"; Flags: nowait runasoriginaluser; Check: Updating

; %LOCALAPPDATA%\Freepad holds notes that were never saved to a file, so uninstalling leaves it alone

[Code]
// Freepad updates itself by starting this as it closes (Updates::installArguments in src/updates.cpp):
//   /SILENT /SUPPRESSMSGBOXES /NORESTART /SP- /UPDATE=<its process id> [/RESTORE]
// Setup waits until that Freepad is gone, installs where and how it did last time, and opens Freepad again.
const
  SYNCHRONIZE = $00100000;

function OpenProcess(Access: Cardinal; Inherit: BOOL; Pid: Cardinal): NativeInt;
external 'OpenProcess@kernel32.dll stdcall';
function WaitForSingleObject(Handle: NativeInt; Milliseconds: Cardinal): Cardinal;
external 'WaitForSingleObject@kernel32.dll stdcall';
function CloseHandle(Handle: NativeInt): BOOL;
external 'CloseHandle@kernel32.dll stdcall';

function UpdatingFrom: Cardinal;
begin
  Result := StrToIntDef(ExpandConstant('{param:UPDATE|0}'), 0);
end;

function Updating: Boolean;
begin
  Result := UpdatingFrom <> 0;
end;

function HasSwitch(const Name: String): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 1 to ParamCount do
    if CompareText(ParamStr(I), Name) = 0 then
      Result := True;
end;

function ReopenWith(Param: String): String;
begin
  Result := '--updated';
  if HasSwitch('/RESTORE') then
    Result := Result + ' --restore';
end;

function InitializeSetup: Boolean;
var
  Process: NativeInt;
begin
  // at most half a minute; if it is still there then, Setup closes it as it does with any program using its files
  if Updating then begin
    Process := OpenProcess(SYNCHRONIZE, False, UpdatingFrom);
    if Process <> 0 then begin
      WaitForSingleObject(Process, 30000);
      CloseHandle(Process);
    end;
  end;
  Result := True;
end;
