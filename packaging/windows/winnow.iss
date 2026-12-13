; ---------------------------------------------------------------------------
; Winnow Windows installer (Inno Setup 6).
;
; Driven by packaging\windows\deploy.ps1, which passes:
;   /DMyAppVersion=<version>   single-sourced from CMake project(VERSION ...)
;   /DSourceDir=<dir>          the deployed build output (build\win-release\app)
;   /DOutputDir=<dir>          where to write WinnowSetup-<version>.exe (repo out\)
;
; SourceDir already contains Winnow.exe, the Qt runtime + plugins (windeployqt),
; the third-party DLLs, the ONNX model, ExifTool, and Winnet — assembled by the
; CMake POST_BUILD steps. We package that whole tree recursively.
; ---------------------------------------------------------------------------

#ifndef MyAppVersion
  #define MyAppVersion "0.0.0"
#endif
#ifndef SourceDir
  #define SourceDir "..\..\build\win-release\app"
#endif
#ifndef OutputDir
  #define OutputDir "..\..\out"
#endif

#define MyAppName "Winnow"
#define MyAppPublisher "Robert Hill"
#define MyAppExeName "Winnow.exe"
#define MyAppURL "https://winnow.ca"

[Setup]
AppId={{2663CS48-9R00-4000-8000-77696E6E6F77}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
; "Winnow 3.0" in Apps & Features and the installer title. AppName, the install
; folder, the shortcuts and Winnow.exe stay "Winnow": the updater relaunches
; Winnow.exe, and a per-version folder or shortcut would be left behind on upgrade.
AppVerName={#MyAppName} {#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
; Always C:\Program Files\Winnow. Installers before 3.02 kept whatever folder an older
; Winnow used (C:\Program Files\Winnow2.05): Inno reuses the previous folder of the same
; AppId. GetInstallDir moves a version-stamped folder to the fixed one and keeps any
; other folder the user chose; ssPostInstall removes the old one.
UsePreviousAppDir=no
DefaultDirName={code:GetInstallDir}
DefaultGroupName={#MyAppName}
DisableProgramGroupPage=yes
UninstallDisplayIcon={app}\{#MyAppExeName}
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir={#OutputDir}
OutputBaseFilename=WinnowSetup-{#MyAppVersion}
Compression=lzma2
SolidCompression=yes
WizardStyle=modern
; Qt 6.11 needs Windows 10 1809 or later; refuse older systems up front instead of
; installing a Winnow that cannot start.
MinVersion=10.0.17763
; Installing needs no administrator: the installer offers "for all users" (Program
; Files, needs admin) or "only for me" (%LOCALAPPDATA%\Programs\Winnow). An update keeps
; the previous choice (UsePreviousPrivileges); the in-app updater also passes /ALLUSERS
; or /CURRENTUSER to match the running copy (Utilities/appinstaller.cpp).
PrivilegesRequired=admin
PrivilegesRequiredOverridesAllowed=dialog commandline

[Languages]
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "{cm:CreateDesktopIcon}"; GroupDescription: "{cm:AdditionalIcons}"; Flags: unchecked
; Winnow versions before 2.05 were installed by the Qt installer (maintenancetool.exe),
; each in its own folder. Offered only when one is still there; ticked by default, so a
; silent in-app update removes them too. User settings and caches are never touched.
Name: "removeold"; Description: "Remove older Winnow versions (your settings are kept)"; Check: HasOldInstalls

[InstallDelete]
; Stale files of an older Winnow (the folder is reused, and Inno only adds and
; overwrites) are removed AFTER the new files are in place -- RemoveStaleFiles, at
; ssPostInstall -- not here: deleted here, they are gone for good if the copy then
; fails, and the previous Winnow the failure path reopens cannot start (measured with
; a forced failure, 2026-12-13).
; Written again below only when this install repairs a broken one (WriteRecoveryMarker).
Type: files; Name: "{app}\recovery.ini"

[UninstallDelete]
; Written by [Code] (WriteRecoveryMarker), so the uninstaller does not know it; without
; this the Winnow folder is left behind holding only recovery.ini.
Type: files; Name: "{app}\recovery.ini"

[Files]
; Whole deployed tree, recursively.
Source: "{#SourceDir}\*"; DestDir: "{app}"; Flags: recursesubdirs createallsubdirs ignoreversion; AfterInstall: NoteInstalled
; License + third-party notices (also compiled into the app: About > Third-party licenses).
Source: "..\..\LICENSE"; DestDir: "{app}"; DestName: "LICENSE.txt"; Flags: ignoreversion
Source: "..\..\THIRD_PARTY_NOTICES.md"; DestDir: "{app}"; Flags: ignoreversion
Source: "..\..\licenses\*"; Excludes: "*.qrc"; DestDir: "{app}\licenses"; Flags: ignoreversion
; Run from {tmp} by FixShortcuts, not installed.
Source: "fixshortcuts.ps1"; Flags: dontcopy

[Icons]
Name: "{group}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"
Name: "{group}\{cm:UninstallProgram,{#MyAppName}}"; Filename: "{uninstallexe}"
Name: "{autodesktop}\{#MyAppName}"; Filename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "{cm:LaunchProgram,{#MyAppName}}"; Flags: nowait postinstall skipifsilent
; In-app update (Utilities/appinstaller.cpp) runs this installer with
;   /SILENT /SUPPRESSMSGBOXES /NORESTART /WAITPID=<Winnow pid> /RELAUNCH=1
; Relaunch Winnow after that silent install. postinstall runs it as the original,
; non-elevated user.
Filename: "{app}\{#MyAppExeName}"; Flags: nowait postinstall skipifnotsilent; Check: ShouldRelaunch

[Code]
const
  SYNCHRONIZE = $00100000;
  INFINITE = $FFFFFFFF;

function OpenProcess(dwDesiredAccess: DWORD; bInheritHandle: BOOL; dwProcessId: DWORD): THandle;
  external 'OpenProcess@kernel32.dll stdcall';
function WaitForSingleObject(hHandle: THandle; dwMilliseconds: DWORD): DWORD;
  external 'WaitForSingleObject@kernel32.dll stdcall';
function CloseHandle(hObject: THandle): BOOL;
  external 'CloseHandle@kernel32.dll stdcall';

{ /WAITPID=<pid>: the in-app updater starts this installer and then quits Winnow.
  Wait for that Winnow process to exit before touching its files. If the user
  declines the quit, the install simply happens whenever Winnow does quit. }
const
  UninstKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall';
  ThisAppKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\{2663CS48-9R00-4000-8000-77696E6E6F77}_is1';

var
  Installed: TStringList;   { every file the Files section wrote (NoteInstalled) }
  StatusFile: String;       { /STATUSFILE=: the in-app updater's install.log, '' if none }
  InstallDone: Boolean;     { reached ssDone: every file is in place }
  PrevDir: String;          { folder of the Winnow this install replaces, '' if none }
  NeedsRecovery: Boolean;   { the previous install is one the stale-file bug broke }
  OldRoots: array of Integer;
  OldKeys: array of String;
  OldDirs: array of String;

{ A folder named Winnow<digit>... (Winnow2.05): the version-stamped folders of 2.05 and
  the Qt installer era. }
function IsVersionStamped(Dir: String): Boolean;
var
  Name: String;
begin
  Name := Lowercase(ExtractFileName(RemoveBackslash(Dir)));
  Result := (Length(Name) > 6) and (Copy(Name, 1, 6) = 'winnow')
            and (Name[7] >= '0') and (Name[7] <= '9');
end;

function SameDir(A, B: String): Boolean;
begin
  Result := CompareText(RemoveBackslash(A), RemoveBackslash(B)) = 0;
end;

function IsUnderProgramFiles(Dir: String): Boolean;
var
  D: String;
begin
  D := Lowercase(AddBackslash(Dir));
  Result := (Pos(Lowercase(AddBackslash(ExpandConstant('{commonpf64}'))), D) = 1)
         or (Pos(Lowercase(AddBackslash(ExpandConstant('{commonpf32}'))), D) = 1);
end;

{ Uninstall entries of pre-2.05 Winnows: DisplayName "Winnow...", uninstalled by the Qt
  installer's maintenancetool.exe. Many point at folders long since deleted. }
procedure ScanOldInstalls(Root: Integer);
var
  Names: TArrayOfString;
  I, N: Integer;
  K, DisplayName, UninstallString, Loc: String;
begin
  if not RegGetSubkeyNames(Root, UninstKey, Names) then exit;
  for I := 0 to GetArrayLength(Names) - 1 do begin
    K := UninstKey + '\' + Names[I];
    if not RegQueryStringValue(Root, K, 'DisplayName', DisplayName) then continue;
    if Pos('winnow', Lowercase(DisplayName)) <> 1 then continue;
    if not RegQueryStringValue(Root, K, 'UninstallString', UninstallString) then continue;
    if Pos('maintenancetool', Lowercase(UninstallString)) = 0 then continue;
    Loc := '';
    RegQueryStringValue(Root, K, 'InstallLocation', Loc);
    Loc := RemoveQuotes(Trim(Loc));
    if Loc = '' then Loc := ExtractFileDir(RemoveQuotes(Trim(UninstallString)));
    N := GetArrayLength(OldKeys);
    SetArrayLength(OldRoots, N + 1);
    SetArrayLength(OldKeys, N + 1);
    SetArrayLength(OldDirs, N + 1);
    OldRoots[N] := Root;
    OldKeys[N] := K;
    OldDirs[N] := Loc;
  end;
end;

function HasOldInstalls(): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 0 to GetArrayLength(OldDirs) - 1 do
    if (OldDirs[I] <> '') and DirExists(OldDirs[I]) then Result := True;
end;

{ [Setup] DefaultDirName. }
function GetInstallDir(Param: String): String;
begin
  if (PrevDir <> '') and not IsVersionStamped(PrevDir) then
    Result := PrevDir
  else
    Result := ExpandConstant('{autopf}\{#MyAppName}');
end;

{ /WAITPID=<pid>: the in-app updater starts this installer and then quits Winnow.
  Wait for that Winnow process to exit before touching its files. If the user
  declines the quit, the install simply happens whenever Winnow does quit. }
function InitializeSetup(): Boolean;
var
  Pid: Integer;
  H: THandle;
begin
  Pid := StrToIntDef(ExpandConstant('{param:waitpid|0}'), 0);
  if Pid > 0 then begin
    H := OpenProcess(SYNCHRONIZE, False, Pid);
    if H <> 0 then begin
      WaitForSingleObject(H, INFINITE);
      CloseHandle(H);
    end;
  end;

  { The in-app updater's status file: the same install.log the macOS and Linux
    finishers write, read by AppInstaller::takeLastInstallFailure at the next start. }
  StatusFile := ExpandConstant('{param:statusfile|}');
  if StatusFile <> '' then
    SaveStringToFile(StatusFile, '=== ' + GetDateTimeString('yyyy-mm-dd hh:nn:ss', '-', ':') +
                     ' install {#MyAppVersion} (Windows)' + #13#10, True);

  PrevDir := '';
  if IsAdminInstallMode then
    RegQueryStringValue(HKLM64, ThisAppKey, 'Inno Setup: App Path', PrevDir)
  else
    RegQueryStringValue(HKCU, ThisAppKey, 'Inno Setup: App Path', PrevDir);
  PrevDir := RemoveBackslash(PrevDir);
  if (PrevDir <> '') and not DirExists(PrevDir) then PrevDir := '';
  { The stale-file bug: an install over 2.05's folder, or a leftover OpenSSL plugin. }
  NeedsRecovery := (PrevDir <> '')
                   and (IsVersionStamped(PrevDir)
                        or FileExists(PrevDir + '\tls\qopensslbackend.dll'));
  Log('Previous install: "' + PrevDir + '", needs recovery: ' + IntToStr(Ord(NeedsRecovery)));

  ScanOldInstalls(HKLM64);
  ScanOldInstalls(HKLM32);
  ScanOldInstalls(HKCU);
  Log('Pre-2.05 Winnow entries found: ' + IntToStr(GetArrayLength(OldKeys)));
  Result := True;
end;

procedure CleanUpOldInstalls();
var
  I: Integer;
  AppDir: String;
begin
  AppDir := ExpandConstant('{app}');

  { The folder this install replaced, when it moved (Winnow2.05 -> Winnow). Its Apps
    entry is this one (same AppId), already rewritten. }
  if (PrevDir <> '') and not SameDir(PrevDir, AppDir)
     and FileExists(PrevDir + '\Winnow.exe') and FileExists(PrevDir + '\unins000.exe') then begin
    if DelTree(PrevDir, True, True, True) then Log('Removed previous folder ' + PrevDir)
    else Log('Could not remove previous folder ' + PrevDir);
  end;

  { Pre-2.05 versions: a dead entry always goes; a live one when the task is ticked. }
  for I := 0 to GetArrayLength(OldKeys) - 1 do begin
    if (OldDirs[I] = '') or not DirExists(OldDirs[I]) then begin
      RegDeleteKeyIncludingSubkeys(OldRoots[I], OldKeys[I]);
      Log('Removed orphaned Apps entry ' + OldKeys[I] + ' (' + OldDirs[I] + ')');
    end
    else if WizardIsTaskSelected('removeold') and not SameDir(OldDirs[I], AppDir)
            and IsUnderProgramFiles(OldDirs[I])
            and FileExists(OldDirs[I] + '\maintenancetool.exe') then begin
      if DelTree(OldDirs[I], True, True, True) then begin
        RegDeleteKeyIncludingSubkeys(OldRoots[I], OldKeys[I]);
        Log('Removed older version ' + OldDirs[I]);
      end
      else Log('Could not remove older version ' + OldDirs[I]);
    end;
  end;
end;

{ Pins, desktop icons and Start Menu entries that point at an old version's Winnow.exe.
  Done by fixshortcuts.ps1 in a 64-bit PowerShell: this 32-bit installer would read and
  save "C:\Program Files\..." shortcut targets as "C:\Program Files (x86)\...". }
procedure FixShortcuts();
var
  Script, LogFile, Params: String;
  Lines: TArrayOfString;
  RC, I: Integer;
begin
  ExtractTemporaryFile('fixshortcuts.ps1');
  Script := ExpandConstant('{tmp}\fixshortcuts.ps1');
  LogFile := ExpandConstant('{tmp}\fixshortcuts.log');
  Params := '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + Script + '"' +
    ' -NewExe "' + ExpandConstant('{app}\{#MyAppExeName}') + '"' +
    ' -Retarget "' + ExpandConstant('{userappdata}') +
      '\Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar|' +
      ExpandConstant('{userdesktop}') + '|' + ExpandConstant('{commondesktop}') + '"' +
    ' -Delete "' + ExpandConstant('{userprograms}') + '|' +
      ExpandConstant('{commonprograms}') + '"' +
    ' -LogFile "' + LogFile + '"';
  // 64-bit install mode: the sys constant is the 64-bit System32, Exec does not redirect
  if not Exec(ExpandConstant('{sys}\WindowsPowerShell\v1.0\powershell.exe'), Params, '',
              SW_HIDE, ewWaitUntilTerminated, RC) then
    Log('Shortcuts not checked: PowerShell did not start (' + IntToStr(RC) + ')')
  else if LoadStringsFromFile(LogFile, Lines) then
    for I := 0 to GetArrayLength(Lines) - 1 do Log(Lines[I]);
end;

{ Tells Winnow (MW::applyInstallRecovery) to start this once in Folders / Browse with
  every panel side open, instead of the layout the broken version left. A fresh id per
  repair; Winnow records the id it handled, since it cannot delete this file. }
procedure WriteRecoveryMarker();
begin
  if not NeedsRecovery then exit;
  SaveStringToFile(ExpandConstant('{app}\recovery.ini'),
                   '[Recovery]' + #13#10 + 'id=' +
                   GetDateTimeString('yyyymmddhhnnss', #0, #0) + #13#10, False);
  Log('Wrote recovery.ini');
end;

procedure NoteInstalled();
begin
  if Installed = nil then begin
    Installed := TStringList.Create;
    Installed.Sorted := True;
    Installed.Duplicates := dupIgnore;
  end;
  Installed.Add(Lowercase(ExpandConstant(CurrentFileName)));
end;

{ Files an older Winnow shipped that this one does not: a .dll beside Winnow.exe or
  anything in a Qt plugin folder that the Files section did not just write. A stale Qt
  plugin is not harmless: 2.05's tls\qopensslbackend.dll (Qt 6.7.2) made Qt 6.11 pick
  OpenSSL, fail to load it, and fail every HTTPS request ("TLS initialization failed").
  Runs only after every new file is in place (ssPostInstall), so a failed install never
  loses a file the previous version needs. }
procedure DeleteUnlisted(Dir: String; DllOnly, Recurse: Boolean);
var
  FR: TFindRec;
  P: String;
begin
  if not DirExists(Dir) then exit;
  if FindFirst(Dir + '\*', FR) then begin
    try
      repeat
        P := Dir + '\' + FR.Name;
        if (FR.Attributes and FILE_ATTRIBUTE_DIRECTORY) <> 0 then begin
          if Recurse and (FR.Name <> '.') and (FR.Name <> '..') then begin
            DeleteUnlisted(P, False, True);
            RemoveDir(P);      { only if now empty }
          end;
        end
        else if (not DllOnly or (CompareText(ExtractFileExt(FR.Name), '.dll') = 0))
                and (Installed.IndexOf(Lowercase(P)) < 0) then begin
          if DeleteFile(P) then Log('Removed stale file ' + P)
          else Log('Could not remove stale file ' + P);
        end;
      until not FindNext(FR);
    finally
      FindClose(FR);
    end;
  end;
end;

procedure RemoveStaleFiles();
var
  AppDir: String;
  Folders: TArrayOfString;
  I: Integer;
begin
  if (Installed = nil) or (Installed.Count = 0) then exit;  { nothing recorded: keep all }
  AppDir := ExpandConstant('{app}');
  DeleteUnlisted(AppDir, True, False);
  { every plugin folder windeployqt has ever produced for Winnow }
  Folders := ['generic', 'iconengines', 'imageformats', 'multimedia', 'networkinformation',
              'platforms', 'platforminputcontexts', 'position', 'printsupport',
              'sqldrivers', 'styles', 'tls', 'bearer', 'translations'];
  for I := 0 to GetArrayLength(Folders) - 1 do begin
    DeleteUnlisted(AppDir + '\' + Folders[I], False, True);
    RemoveDir(AppDir + '\' + Folders[I]);
  end;
end;

{ Microsoft's Visual C++ runtime, which Winnow.exe, Qt and OpenCV link against.
  windeployqt puts its installer (vc_redist.x64.exe) beside Winnow.exe, but nothing ran
  it: a PC without the runtime -- or with one older than the build's -- could not start
  Winnow ("VCRUNTIME140_1.dll was not found") or crashed. The build machines always have
  it, so no test there could see this. Installed only when missing or older than the
  bundled one; an all-users install has the rights already, a per-user one asks. }
{ <0, 0, >0 for dotted versions such as 14.44.35211.0 }
function CompareDotted(A, B: String): Integer;
var
  PA, PB, I: Integer;
  SA, SB: String;
begin
  Result := 0;
  for I := 1 to 4 do begin
    PA := Pos('.', A); PB := Pos('.', B);
    if PA > 0 then begin SA := Copy(A, 1, PA - 1); A := Copy(A, PA + 1, MaxInt); end
    else begin SA := A; A := ''; end;
    if PB > 0 then begin SB := Copy(B, 1, PB - 1); B := Copy(B, PB + 1, MaxInt); end
    else begin SB := B; B := ''; end;
    Result := StrToIntDef(SA, 0) - StrToIntDef(SB, 0);
    if Result <> 0 then exit;
  end;
end;

function InstalledVCRuntime(): String;
var
  Major, Minor, Bld: Cardinal;
  K: String;
begin
  Result := '';
  K := 'SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\x64';
  if RegQueryDWordValue(HKLM64, K, 'Major', Major) and RegQueryDWordValue(HKLM64, K, 'Minor', Minor)
     and RegQueryDWordValue(HKLM64, K, 'Bld', Bld) then
    Result := IntToStr(Major) + '.' + IntToStr(Minor) + '.' + IntToStr(Bld) + '.0'
  else if RegQueryDWordValue(HKLM32, K, 'Major', Major) and RegQueryDWordValue(HKLM32, K, 'Minor', Minor)
     and RegQueryDWordValue(HKLM32, K, 'Bld', Bld) then
    Result := IntToStr(Major) + '.' + IntToStr(Minor) + '.' + IntToStr(Bld) + '.0';
end;

procedure InstallVCRuntime();
var
  Redist, Bundled, Have: String;
  RC: Integer;
  Started: Boolean;
begin
  Redist := ExpandConstant('{app}\vc_redist.x64.exe');
  if not FileExists(Redist) then begin
    Log('VC runtime: no vc_redist.x64.exe to install');
    exit;
  end;
  if not GetVersionNumbersString(Redist, Bundled) then Bundled := '';
  Have := InstalledVCRuntime();
  Log('VC runtime: installed "' + Have + '", bundled "' + Bundled + '"');
  if (Have <> '') and (Bundled <> '') and (CompareDotted(Have, Bundled) >= 0) then exit;
  if IsAdminInstallMode then
    Started := Exec(Redist, '/install /quiet /norestart', '', SW_HIDE,
                    ewWaitUntilTerminated, RC)
  else
    Started := ShellExec('runas', Redist, '/install /quiet /norestart', '', SW_HIDE,
                         ewWaitUntilTerminated, RC);
  { 0 installed, 1638 a newer one is there, 3010 installed (restart pending) }
  if not Started then
    Log('VC runtime: could not start vc_redist (' + IntToStr(RC) + ')')
  else
    Log('VC runtime: vc_redist exit ' + IntToStr(RC));
  if Started and (RC <> 0) and (RC <> 1638) and (RC <> 3010) and (StatusFile <> '') then
    SaveStringToFile(StatusFile, 'WARNING: the Microsoft Visual C++ runtime did not install (code ' +
                     IntToStr(RC) + ')' + #13#10, True);
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
  if CurStep = ssPostInstall then begin
    RemoveStaleFiles();
    InstallVCRuntime();
    { Old installs live in Program Files and HKLM: only an all-users install may touch
      them. }
    if IsAdminInstallMode then CleanUpOldInstalls();
    FixShortcuts();
    WriteRecoveryMarker();
  end
  else if CurStep = ssDone then begin
    InstallDone := True;
    if StatusFile <> '' then
      SaveStringToFile(StatusFile, 'installed' + #13#10, True);
  end;
end;

{ A silent in-app update that stops before the end (a file in use, a full disk, an
  error) left the user with Winnow closed and no word: the relaunch below is only for
  a finished install. Now the reason goes to the status file, which Winnow reports at
  its next start, and the Winnow that is there -- the new one if it got that far, else
  the previous one -- is opened again. }
procedure DeinitializeSetup();
var
  Exe: String;
  RC: Integer;
begin
  if InstallDone or (StatusFile = '') then exit;
  SaveStringToFile(StatusFile, 'FAILED: the Windows installer stopped before it finished' +
                   ' (its log is install-win.log beside this file)' + #13#10, True);
  if ExpandConstant('{param:relaunch|0}') <> '1' then exit;
  Exe := '';
  if PrevDir <> '' then Exe := PrevDir + '\{#MyAppExeName}';
  if (Exe <> '') and FileExists(Exe) then
    ExecAsOriginalUser(Exe, '', '', SW_SHOWNORMAL, ewNoWait, RC);
end;

function ShouldRelaunch(): Boolean;
begin
  Result := ExpandConstant('{param:relaunch|0}') = '1';
end;
