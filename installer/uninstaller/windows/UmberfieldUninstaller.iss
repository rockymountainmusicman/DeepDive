; Umberfield Uninstaller for Windows (Inno Setup 6). It installs nothing: its wizard finds Umberfield Audio products and removes the ones you pick.
; Every product's installer puts the finished program in C:\Program Files\Umberfield Audio, with a Start menu entry in the Umberfield Audio folder.
; The maker was called uFx Audio before: what is still in the old uFx Audio folders is found and removed as well.
; Without questions (used by the tests):
;   "Umberfield Uninstaller.exe" /VERYSILENT /PRODUCTS=all|TheKing,Oxyde /LIBRARY=keep|zip|remove /SESSIONS=keep|zip|remove /POWER=restore|keep
#define VersionFile FileOpen(AddBackslash(SourcePath) + "..\version.txt")
#define MyVersion Trim(FileRead(VersionFile))
#expr FileClose(VersionFile)

[Setup]
AppId=uFxAudio.Uninstaller
AppName=Umberfield Uninstaller
AppVersion={#MyVersion}
VersionInfoVersion={#MyVersion}
AppPublisher=Umberfield Audio
CreateAppDir=no
Uninstallable=no
PrivilegesRequired=admin
UsedUserAreasWarning=no
ArchitecturesAllowed=x64compatible
ArchitecturesInstallIn64BitMode=x64compatible
OutputDir=Output
OutputBaseFilename=Umberfield Uninstaller
SetupIconFile=..\..\Umberfield.ico
WizardSmallImageFile=..\..\Umberfield-wizard.bmp,..\..\Umberfield-wizard-2x.bmp
WizardStyle=modern
DisableWelcomePage=yes
CloseApplications=no
Compression=lzma2

[Files]
Source: "..\products.txt"; Flags: dontcopy
Source: "helper.ps1"; Flags: dontcopy

[Messages]
SetupAppTitle=Umberfield Uninstaller
SetupWindowTitle=Umberfield Uninstaller
ButtonInstall=&Remove
WizardReady=Ready to remove
ReadyLabel1=Nothing has been removed yet. This is everything that will go:
ReadyLabel2a=Click Remove to go on, or Back to change something.
ReadyLabel2b=Click Remove to go on.
WizardPreparing=Getting ready
PreparingDesc=Nothing has been removed yet.
CannotContinue=Nothing was removed. Click Cancel to leave.
WizardInstalling=Removing
InstallingLabel=Please wait while the products you picked are removed.
FinishedHeadingLabel=Finished
FinishedLabelNoIcons=Done.
FinishedLabel=Done.
ClickFinish=Click Finish to close.
ExitSetupTitle=Leave Umberfield Uninstaller
ExitSetupMessage=Leave now? Nothing has been removed.

[Code]
type
  TProduct = record
    Id, Title, FileName, AppId, Settings, Lib, Sessions: String;
  end;

const
  UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\';
  Vendors = 'Umberfield Audio|uFx|uFx Audio|SparkAudio|OctaveFuzz Audio|GoldDrive Audio|TheHorseman Audio|TheKing Audio|TheSculptor Audio|TheSteward Audio|TheWorkshop Audio|uF76 Audio|';

var
  Products: array of TProduct;
  Found: array of Integer;           { what is on this computer, as places in Products }
  ProductPage, FilesPage: TWizardPage;
  ProductList: TNewCheckListBox;
  LibPanel, SesPanel: TPanel;
  LibRadio, SesRadio: array of TNewRadioButton;
  LibSize, SesSize: TNewStaticText;
  PowerBox: TNewCheckBox;
  LibThere, SesThere, PowerThere, Done: Boolean;
  ZipFile, Problems: String;

{ ---- the list of products and where their files are ---- }

function NextPart(var S: String; const Sep: String): String;
var
  I: Integer;
begin
  I := Pos(Sep, S);
  if I = 0 then begin Result := S; S := ''; end
  else begin Result := Copy(S, 1, I - 1); S := Copy(S, I + Length(Sep), Length(S)); end;
end;

procedure LoadProducts();
var
  Lines: TArrayOfString;
  I, N: Integer;
  S: String;
  P: TProduct;
begin
  ExtractTemporaryFile('products.txt');
  if not LoadStringsFromFile(ExpandConstant('{tmp}\products.txt'), Lines) then RaiseException('products.txt could not be read');
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    S := Trim(Lines[I]);
    if (S = '') or (S[1] = '#') then Continue;
    P.Id := NextPart(S, '|'); P.Title := NextPart(S, '|'); P.FileName := NextPart(S, '|'); P.AppId := NextPart(S, '|');
    P.Settings := NextPart(S, '|'); P.Lib := NextPart(S, '|'); P.Sessions := NextPart(S, '|');
    if (P.Id = '') or (P.Title = '') or (P.FileName = '') or (P.AppId = '') then RaiseException('Bad line in products.txt: ' + Lines[I]);
    N := GetArrayLength(Products);
    SetArrayLength(Products, N + 1);
    Products[N] := P;
  end;
end;

function There(const Path: String): Boolean;
begin
  Result := FileExists(Path) or DirExists(Path);
end;

procedure AddIf(L: TStringList; const Path: String);
begin
  if There(Path) and (L.IndexOf(Path) < 0) then L.Add(Path);
end;

{ a plugin outside our own folder is only ours if it says so itself }
function Ours(const Bundle: String): Boolean;
var
  Info: AnsiString;
  V: String;
begin
  Result := False;
  if not LoadStringFromFile(Bundle + '\Contents\Resources\moduleinfo.json', Info) then Exit;
  V := Vendors;
  while V <> '' do
    if Pos('"Vendor": "' + NextPart(V, '|') + '"', String(Info)) > 0 then begin Result := True; Exit; end;
end;

procedure AddOurs(L: TStringList; const Bundle: String);
begin
  if DirExists(Bundle) and Ours(Bundle) then AddIf(L, Bundle);
end;

function Wide(const T: String): String;      { the text as a shortcut stores it: two bytes for each letter }
var
  I: Integer;
begin
  Result := '';
  for I := 1 to Length(T) do Result := Result + T[I] + #0;
end;

{ a shortcut is ours if it leads into the Umberfield Audio folder, or the uFx Audio folder from before }
procedure AddShortcut(L: TStringList; const Lnk: String);
var
  Raw: AnsiString;
  S: String;
begin
  if not LoadStringFromFile(Lnk, Raw) then Exit;
  S := String(Raw);
  if (Pos('\Umberfield Audio\', S) > 0) or (Pos('\uFx Audio\', S) > 0) or (Pos(Wide('Umberfield Audio'), S) > 0) or (Pos(Wide('uFx Audio'), S) > 0) then AddIf(L, Lnk);
end;

procedure AddPlaces(L: TStringList; Places: String);
var
  S: String;
begin
  while Places <> '' do begin
    S := NextPart(Places, ';');
    StringChangeEx(S, '/', '\', True);
    if Length(S) < 3 then Continue;
    if Copy(S, 1, 2) = 'a:' then AddIf(L, ExpandConstant('{userappdata}\') + Copy(S, 3, Length(S)));
    if Copy(S, 1, 2) = 'd:' then AddIf(L, ExpandConstant('{userdocs}\') + Copy(S, 3, Length(S)));
  end;
end;

procedure AddPaths(L: TStringList; const P: TProduct; const Kind: String);
var
  F: String;
begin
  F := P.FileName;
  if Kind = 'programs' then begin
    AddIf(L, ExpandConstant('{commoncf64}\VST3\Umberfield Audio\') + F + '.vst3');
    AddIf(L, ExpandConstant('{commoncf64}\VST3\uFx Audio\') + F + '.vst3');
    AddOurs(L, ExpandConstant('{commoncf64}\VST3\') + F + '.vst3');
    AddOurs(L, ExpandConstant('{localappdata}\Programs\Common\VST3\') + F + '.vst3');
    AddOurs(L, ExpandConstant('{localappdata}\Programs\Common\VST3\Umberfield Audio\') + F + '.vst3');
    AddOurs(L, ExpandConstant('{localappdata}\Programs\Common\VST3\uFx Audio\') + F + '.vst3');
    AddIf(L, ExpandConstant('{commonpf64}\Umberfield Audio\') + F);
    AddIf(L, ExpandConstant('{commonpf64}\uFx Audio\') + F);
    AddShortcut(L, ExpandConstant('{commonprograms}\Umberfield Audio\') + P.Title + '.lnk');
    AddShortcut(L, ExpandConstant('{commonprograms}\uFx Audio\') + P.Title + '.lnk');
    AddShortcut(L, ExpandConstant('{commonprograms}\Umberfield Audio\') + P.Title + ' Manual.lnk');
    AddShortcut(L, ExpandConstant('{commonprograms}\uFx Audio\') + P.Title + ' Manual.lnk');
    AddShortcut(L, ExpandConstant('{commondesktop}\') + P.Title + '.lnk');
    AddShortcut(L, ExpandConstant('{commondesktop}\') + P.Title + ' Manual.lnk');
  end;
  if Kind = 'settings' then begin
    AddIf(L, ExpandConstant('{userappdata}\') + F + '\' + F + '.settings');
    AddPlaces(L, P.Settings);
  end;
  if Kind = 'library' then begin
    AddIf(L, ExpandConstant('{userdocs}\Umberfield Presets\') + P.Title);
    AddIf(L, ExpandConstant('{userdocs}\uFx Presets\') + P.Title);
    AddIf(L, ExpandConstant('{userdocs}\Umberfield Presets\') + F);
    AddIf(L, ExpandConstant('{userdocs}\uFx Presets\') + F);
    AddPlaces(L, P.Lib);
  end;
  if Kind = 'sessions' then AddPlaces(L, P.Sessions);
end;

function HasUninstaller(const P: TProduct): Boolean;
begin
  Result := RegKeyExists(HKLM64, UninstallKey + P.AppId + '_is1');
end;

function CountPaths(const P: TProduct; const Kind: String): Integer;
var
  L: TStringList;
begin
  L := TStringList.Create;
  AddPaths(L, P, Kind);
  Result := L.Count;
  L.Free;
end;

function Installed(const P: TProduct): Boolean;
begin
  Result := HasUninstaller(P) or (CountPaths(P, 'programs') > 0);
end;

function AnyIn(const Maker: String): Boolean;       { plugins or program folders in this maker's folders }
var
  F: TFindRec;
begin
  Result := False;
  if FindFirst(ExpandConstant('{commoncf64}\VST3\') + Maker + '\*.vst3', F) then begin FindClose(F); Result := True; Exit; end;
  if FindFirst(ExpandConstant('{commonpf64}\') + Maker + '\*', F) then
    try
      repeat
        if (F.Name <> '.') and (F.Name <> '..') and (F.Attributes and FILE_ATTRIBUTE_DIRECTORY <> 0) then Result := True;
      until not FindNext(F);
    finally
      FindClose(F);
    end;
end;

{ any product left, also one that is newer than this list }
function AnyInstalled(): Boolean;
var
  I: Integer;
begin
  Result := False;
  for I := 0 to GetArrayLength(Products) - 1 do
    if Installed(Products[I]) then begin Result := True; Exit; end;
  Result := AnyIn('Umberfield Audio') or AnyIn('uFx Audio');
end;

function InitializeSetup(): Boolean;
var
  I, N: Integer;
begin
  LoadProducts();
  for I := 0 to GetArrayLength(Products) - 1 do
    if Installed(Products[I]) or (CountPaths(Products[I], 'settings') + CountPaths(Products[I], 'library') + CountPaths(Products[I], 'sessions') > 0) then begin
      N := GetArrayLength(Found);
      SetArrayLength(Found, N + 1);
      Found[N] := I;
    end;
  Result := GetArrayLength(Found) > 0;
  if not Result then SuppressibleMsgBox('No Umberfield Audio products were found on this computer.', mbInformation, MB_OK, IDOK);
end;

{ ---- what the user picked ---- }

function Picked(I: Integer): Boolean;       { I: a place in Found }
var
  S: String;
begin
  if WizardSilent() then begin
    S := ExpandConstant('{param:PRODUCTS|}');
    Result := (CompareText(S, 'all') = 0) or (Pos(',' + Lowercase(Products[Found[I]].Id) + ',', ',' + Lowercase(S) + ',') > 0);
  end else
    Result := ProductList.Checked[I + 1];
end;

function CollectPaths(const Kind: String): TStringList;
var
  I: Integer;
begin
  Result := TStringList.Create;
  for I := 0 to GetArrayLength(Found) - 1 do
    if Picked(I) then AddPaths(Result, Products[Found[I]], Kind);
end;

function Choice(const Kind: String): String;     { keep, zip or remove }
var
  R: array of TNewRadioButton;
begin
  Result := 'keep';
  if WizardSilent() then begin
    if Kind = 'library' then Result := Lowercase(ExpandConstant('{param:LIBRARY|keep}'))
    else Result := Lowercase(ExpandConstant('{param:SESSIONS|keep}'));
    if (Result <> 'zip') and (Result <> 'remove') then Result := 'keep';
    Exit;
  end;
  if ((Kind = 'library') and not LibThere) or ((Kind = 'sessions') and not SesThere) then Exit;
  if Kind = 'library' then R := LibRadio else R := SesRadio;
  if R[1].Checked then Result := 'zip';
  if R[2].Checked then Result := 'remove';
end;

{ ---- helper.ps1 does the work on the user's own files: size, zip, recycle, power ---- }

function Helper(const Mode: String; L: TStringList; const Target: String; var Answer: String): Boolean;
var
  Lines: TArrayOfString;
  I, Code: Integer;
  Tmp: String;
begin
  Tmp := ExpandConstant('{tmp}\');
  ExtractTemporaryFile('helper.ps1');
  SetArrayLength(Lines, L.Count);
  for I := 0 to L.Count - 1 do Lines[I] := L[I];
  SaveStringsToUTF8File(Tmp + 'list.txt', Lines, False);
  DeleteFile(Tmp + 'answer.txt');
  Result := Exec(ExpandConstant('{sysnative}\WindowsPowerShell\v1.0\powershell.exe'),
    '-NoProfile -NonInteractive -ExecutionPolicy Bypass -File "' + Tmp + 'helper.ps1" -Mode ' + Mode + ' -Work "' + ExpandConstant('{tmp}') + '"' +
    ' -Docs "' + ExpandConstant('{userdocs}') + '" -AppData "' + ExpandConstant('{userappdata}') + '" -Target "' + Target + '"',
    '', SW_HIDE, ewWaitUntilTerminated, Code) and (Code = 0);
  Answer := '';
  if LoadStringsFromFile(Tmp + 'answer.txt', Lines) then
    for I := 0 to GetArrayLength(Lines) - 1 do begin
      if Answer <> '' then Answer := Answer + #13#10;
      Answer := Answer + Lines[I];
    end;
  if (not Result) and (Answer = '') then Answer := 'Windows PowerShell could not be started.';
  Log('helper ' + Mode + ': ' + Answer);
end;

function UndoFile(): String;
begin
  Result := ExpandConstant('{userappdata}\uFx Audio\Modular DAW\system-check-undo.xml');
end;

function PowerChanged(): Boolean;           { the DAW's System Check changed Windows settings and noted the old ones }
var
  X: AnsiString;
  I: Integer;
begin
  Result := False;
  for I := 0 to GetArrayLength(Found) - 1 do
    if Picked(I) and (Products[Found[I]].Id = 'ModularDAW') and LoadStringFromFile(UndoFile(), X) then
      Result := (Pos('<powerplan ', String(X)) > 0) or (Pos('<usb ', String(X)) > 0) or (Pos('<cpumin ', String(X)) > 0) or (Pos('<priority ', String(X)) > 0);
end;

function RestorePower(): Boolean;
begin
  if WizardSilent() then Result := PowerChanged() and (CompareText(ExpandConstant('{param:POWER|restore}'), 'keep') <> 0)
  else Result := PowerThere and PowerBox.Checked;
end;

{ ---- the pages ---- }

function MakeChoice(Top: Integer; const Title: String; var Size: TNewStaticText; var R: array of TNewRadioButton): TPanel;
var
  T: TNewStaticText;
  I: Integer;
begin
  Result := TPanel.Create(FilesPage);
  Result.Parent := FilesPage.Surface;
  Result.BevelOuter := bvNone;
  Result.ParentBackground := False;
  Result.Color := clWindow;
  Result.SetBounds(0, Top, FilesPage.SurfaceWidth, ScaleY(94));
  T := TNewStaticText.Create(FilesPage);
  T.Parent := Result; T.Caption := Title; T.Font.Style := [fsBold];
  Size := TNewStaticText.Create(FilesPage);
  Size.Parent := Result; Size.Top := ScaleY(16);
  SetArrayLength(R, 3);
  for I := 0 to 2 do begin
    R[I] := TNewRadioButton.Create(FilesPage);
    R[I].Parent := Result;
    R[I].SetBounds(ScaleX(8), ScaleY(34 + 19 * I), Result.Width - ScaleX(8), ScaleY(18));
  end;
  R[0].Caption := 'Keep them where they are';
  R[1].Caption := 'Save them in a zip on my Desktop, then remove them';
  R[2].Caption := 'Remove them without saving';
  R[0].Checked := True;
end;

procedure InitializeWizard();
var
  I: Integer;
  S: String;
begin
  ProductPage := CreateCustomPage(wpWelcome, 'What do you want to remove?', 'These Umberfield Audio products are on this computer. Close your DAW before you go on.');
  ProductList := TNewCheckListBox.Create(ProductPage);
  ProductList.Parent := ProductPage.Surface;
  ProductList.SetBounds(0, 0, ProductPage.SurfaceWidth, ProductPage.SurfaceHeight);
  ProductList.Anchors := [akLeft, akTop, akRight, akBottom];
  ProductList.AddCheckBox('Everything', '', 0, False, True, True, False, nil);
  for I := 0 to GetArrayLength(Found) - 1 do begin
    S := '';
    if not Installed(Products[Found[I]]) then S := 'only its files are left';
    ProductList.AddCheckBox(Products[Found[I]].Title, S, 1, False, True, False, True, nil);
  end;

  FilesPage := CreateCustomPage(ProductPage.ID, 'What about your own files?', 'Uninstalling does not need to touch them. You decide.');
  LibPanel := MakeChoice(0, 'Presets, rigs, NAMs and IRs', LibSize, LibRadio);
  SesPanel := MakeChoice(ScaleY(100), 'Modular DAW sessions and recordings', SesSize, SesRadio);
  PowerBox := TNewCheckBox.Create(FilesPage);
  PowerBox.Parent := FilesPage.Surface;
  PowerBox.SetBounds(0, ScaleY(204), FilesPage.SurfaceWidth, ScaleY(18));
  PowerBox.Caption := 'Put back the Windows settings that the DAW''s System Check changed';
  PowerBox.Checked := True;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  I: Integer;
  L: TStringList;
  S: String;
begin
  Result := True;
  if (CurPageID <> ProductPage.ID) or WizardSilent() then Exit;
  Result := False;
  for I := 0 to GetArrayLength(Found) - 1 do if Picked(I) then Result := True;
  if not Result then begin MsgBox('Tick at least one product first.', mbInformation, MB_OK); Exit; end;

  WizardForm.NextButton.Enabled := False;
  try
    L := CollectPaths('library');
    LibThere := L.Count > 0;
    if LibThere then begin Helper('size', L, '', S); LibSize.Caption := S; end;
    L.Free;
    L := CollectPaths('sessions');
    SesThere := L.Count > 0;
    if SesThere then begin Helper('size', L, '', S); SesSize.Caption := S + '. Sessions you saved in other folders are never touched.'; end;
    L.Free;
  finally
    WizardForm.NextButton.Enabled := True;
  end;
  PowerThere := PowerChanged();
  LibPanel.Visible := LibThere;
  SesPanel.Visible := SesThere;
  PowerBox.Visible := PowerThere;
  if LibThere then SesPanel.Top := ScaleY(100) else SesPanel.Top := 0;
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := (PageID = FilesPage.ID) and not (LibThere or SesThere or PowerThere);
end;

function NewZipName(): String;
var
  Base: String;
  I: Integer;
begin
  Base := ExpandConstant('{userdesktop}\Umberfield Audio backup ') + GetDateTimeString('yyyy-mm-dd', '-', ':');
  Result := Base + '.zip';
  I := 2;
  while There(Result) do begin Result := Base + ' (' + IntToStr(I) + ').zip'; I := I + 1; end;
end;

function UpdateReadyMemo(Space, NewLine, MemoUserInfoInfo, MemoDirInfo, MemoTypeInfo, MemoComponentsInfo, MemoGroupInfo, MemoTasksInfo: String): String;
var
  I, K: Integer;
  L: TStringList;
  Kind, C: String;
begin
  Result := '';
  for I := 0 to GetArrayLength(Found) - 1 do
    if Picked(I) then begin
      Result := Result + Products[Found[I]].Title + NewLine;
      L := TStringList.Create;
      AddPaths(L, Products[Found[I]], 'programs');
      AddPaths(L, Products[Found[I]], 'settings');
      for K := 0 to L.Count - 1 do Result := Result + Space + L[K] + NewLine;
      if (L.Count = 0) and not Installed(Products[Found[I]]) and (Choice('library') = 'keep') then
        Result := Result + Space + 'nothing to remove, because you keep its files' + NewLine;
      L.Free;
    end;
  ZipFile := '';
  for K := 0 to 1 do begin
    if K = 0 then Kind := 'library' else Kind := 'sessions';
    C := Choice(Kind);
    L := CollectPaths(Kind);
    if (C <> 'keep') and (L.Count > 0) then begin
      if C = 'zip' then ZipFile := NewZipName();
      Result := Result + NewLine + 'Your own files, to the Recycle Bin';
      if C = 'zip' then Result := Result + ' (saved in the zip first)';
      Result := Result + ':' + NewLine;
      for I := 0 to L.Count - 1 do Result := Result + Space + L[I] + NewLine;
    end;
    L.Free;
  end;
  if ZipFile <> '' then Result := Result + NewLine + 'Zip:' + NewLine + Space + ZipFile + NewLine;
  if RestorePower() then Result := Result + NewLine + 'Windows power and scheduling settings go back to what they were before the System Check.' + NewLine;
end;

{ ---- doing it ---- }

{ The zip comes first. If it cannot be made and checked, the wizard stops here and nothing has been removed. }
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  L, M: TStringList;
  S: String;
begin
  Result := '';
  L := TStringList.Create;
  if Choice('library') = 'zip' then begin M := CollectPaths('library'); L.AddStrings(M); M.Free; end;
  if Choice('sessions') = 'zip' then begin M := CollectPaths('sessions'); L.AddStrings(M); M.Free; end;
  ZipFile := '';
  if L.Count > 0 then begin
    ZipFile := NewZipName();
    WizardForm.PreparingLabel.Visible := True;
    WizardForm.PreparingLabel.Caption := 'Saving your files in a zip on the Desktop. Big sessions can take several minutes.';
    WizardForm.Refresh;
    if not Helper('zip', L, ZipFile, S) then begin
      ZipFile := '';
      Result := 'The zip could not be made, so nothing was removed.' + #13#10#13#10 + S;
    end;
  end;
  L.Free;
end;

procedure Wipe(const Path: String);
begin
  if (Pos('..', Path) > 0) or (Length(Path) < 12) then Exit;
  if DirExists(Path) then DelTree(Path, True, True, True) else DeleteFile(Path);
  if There(Path) then Problems := Problems + Path + #13#10 else Log('Removed ' + Path);
end;

procedure WipeAll(L: TStringList);
var
  I: Integer;
begin
  for I := 0 to L.Count - 1 do Wipe(L[I]);
  L.Free;
end;

procedure RunUninstaller(const P: TProduct);
var
  Key, Exe: String;
  Code, I: Integer;
begin
  Key := UninstallKey + P.AppId + '_is1';        { only written by an administrator, so it is safe to run }
  if not RegQueryStringValue(HKLM64, Key, 'UninstallString', Exe) then Exit;
  Exe := RemoveQuotes(Exe);
  if not FileExists(Exe) then begin              { its uninstaller is gone: only the entry under Apps is left }
    RegDeleteKeyIncludingSubkeys(HKLM64, Key);
    Exit;
  end;
  Exec(Exe, '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART', '', SW_HIDE, ewWaitUntilTerminated, Code);
  for I := 1 to 120 do begin                     { it finishes in a second process }
    if not RegKeyExists(HKLM64, Key) and not FileExists(Exe) then Break;
    Sleep(250);
  end;
  Log(P.Title + ': its own uninstaller finished with code ' + IntToStr(Code));
  if RegKeyExists(HKLM64, Key) then Problems := Problems + P.Title + ' (its own uninstaller did not finish)' + #13#10;
end;

procedure RemoveAssociation();
var
  S: String;
begin
  if RegQueryStringValue(HKLM64, 'Software\Classes\.mdaw', '', S) and (S = 'uFxAudio.ModularDAW.Session') then begin
    RegDeleteValue(HKLM64, 'Software\Classes\.mdaw', '');
    RegDeleteKeyIfEmpty(HKLM64, 'Software\Classes\.mdaw');
  end;
  RegDeleteKeyIncludingSubkeys(HKLM64, 'Software\Classes\uFxAudio.ModularDAW.Session');
  RegDeleteKeyIncludingSubkeys(HKCU, 'Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.mdaw');
end;

procedure RemoveProduct(const P: TProduct);
var
  L: TStringList;
  KeepSettings: Boolean;
  S: String;
begin
  KeepSettings := False;
  if (P.Id = 'ModularDAW') and RestorePower() then begin
    L := TStringList.Create;
    if not Helper('power', L, UndoFile(), S) then begin
      Problems := Problems + 'Windows power settings: ' + S + #13#10;
      KeepSettings := True;                      { the old values are noted there }
    end;
    L.Free;
  end;
  RunUninstaller(P);
  L := TStringList.Create; AddPaths(L, P, 'programs'); WipeAll(L);
  if not KeepSettings then begin L := TStringList.Create; AddPaths(L, P, 'settings'); WipeAll(L); end;
  if P.Id = 'ModularDAW' then RemoveAssociation();
end;

procedure CurStepChanged(CurStep: TSetupStep);
var
  I, K, N, Total: Integer;
  L: TStringList;
  Kind, S: String;
begin
  if CurStep <> ssInstall then Exit;
  WizardForm.CancelButton.Enabled := False;
  Total := 1; N := 0;
  for I := 0 to GetArrayLength(Found) - 1 do if Picked(I) then Total := Total + 1;
  WizardForm.ProgressGauge.Max := Total;
  for I := 0 to GetArrayLength(Found) - 1 do
    if Picked(I) then begin
      WizardForm.StatusLabel.Caption := 'Removing ' + Products[Found[I]].Title + '...';
      WizardForm.Refresh;
      RemoveProduct(Products[Found[I]]);
      N := N + 1;
      WizardForm.ProgressGauge.Position := N;
      Done := True;
    end;
  for K := 0 to 1 do begin
    if K = 0 then Kind := 'library' else Kind := 'sessions';
    if Choice(Kind) <> 'keep' then begin
      WizardForm.StatusLabel.Caption := 'Moving your files to the Recycle Bin...';
      WizardForm.Refresh;
      L := CollectPaths(Kind);
      if (L.Count > 0) and not Helper('recycle', L, '', S) then Problems := Problems + S + #13#10;
      L.Free;
    end;
  end;
  for I := 0 to GetArrayLength(Found) - 1 do
    if Picked(I) then RemoveDir(ExpandConstant('{userappdata}\') + Products[Found[I]].FileName);   { RemoveDir only takes empty folders }
  RemoveDir(ExpandConstant('{userdocs}\Umberfield Presets'));
  RemoveDir(ExpandConstant('{userdocs}\uFx Presets'));
  RemoveDir(ExpandConstant('{userappdata}\Umberfield Audio'));
  RemoveDir(ExpandConstant('{userappdata}\uFx Audio'));
  RemoveDir(ExpandConstant('{userappdata}\uFx'));
  RemoveDir(ExpandConstant('{localappdata}\Programs\Common\VST3\Umberfield Audio'));
  RemoveDir(ExpandConstant('{localappdata}\Programs\Common\VST3\uFx Audio'));
  RemoveDir(ExpandConstant('{commoncf64}\VST3\Umberfield Audio'));
  RemoveDir(ExpandConstant('{commoncf64}\VST3\uFx Audio'));
  WizardForm.ProgressGauge.Position := Total;
  if Problems <> '' then Log('PROBLEMS: ' + Problems);
end;

procedure CurPageChanged(CurPageID: Integer);
var
  S: String;
begin
  if CurPageID <> wpFinished then Exit;
  if Problems = '' then S := 'The Umberfield Audio products you picked are gone.'
  else S := 'Some things could not be removed. Close your DAW and any Umberfield app, then try again:' + #13#10#13#10 + Problems;
  if (LibThere and (Choice('library') = 'keep')) or (SesThere and (Choice('sessions') = 'keep')) then
    S := S + #13#10#13#10 + 'The files you chose to keep are where they were.';
  if ZipFile <> '' then S := S + #13#10#13#10 + 'Your files are saved in:' + #13#10 + ZipFile;
  if (Choice('library') <> 'keep') or (Choice('sessions') <> 'keep') then
    S := S + #13#10#13#10 + 'What you removed of your own files is in the Recycle Bin until you empty it.';
  WizardForm.FinishedLabel.AutoSize := False;
  WizardForm.FinishedLabel.Height := WizardForm.FinishedPage.Height - WizardForm.FinishedLabel.Top;
  WizardForm.FinishedLabel.Caption := S;
end;

{ When no product is left, this program goes too. It is still running, so a small command deletes it a moment later. }
procedure DeinitializeSetup();
var
  Dir, Exe, Menu: String;
  Code: Integer;
begin
  if not Done or AnyInstalled() then Exit;
  DeleteFile(ExpandConstant('{commonprograms}\uFx Audio\uFx Uninstaller.lnk'));
  RemoveDir(ExpandConstant('{commonprograms}\uFx Audio'));
  Exe := ExpandConstant('{commonpf64}\uFx Audio\uFx Uninstaller.exe');
  RegDeleteValue(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\SharedDLLs', Exe);
  DeleteFile(Exe);
  RemoveDir(ExpandConstant('{commonpf64}\uFx Audio'));
  Dir := ExpandConstant('{commonpf64}\Umberfield Audio');
  Exe := Dir + '\Umberfield Uninstaller.exe';
  Menu := ExpandConstant('{commonprograms}\Umberfield Audio');
  DeleteFile(Menu + '\Umberfield Uninstaller.lnk');
  RemoveDir(Menu);
  RegDeleteValue(HKLM64, 'Software\Microsoft\Windows\CurrentVersion\SharedDLLs', Exe);
  if FileExists(Exe) then
    Exec(ExpandConstant('{sysnative}\cmd.exe'), '/d /c "for /l %i in (1,1,60) do (del /f /q "' + Exe + '" 2>nul & if not exist "' + Exe +
      '" (rmdir "' + Dir + '" 2>nul & exit) & ping -n 2 127.0.0.1 >nul)"', ExpandConstant('{sys}'), SW_HIDE, ewNoWait, Code)
  else
    RemoveDir(Dir);
end;
