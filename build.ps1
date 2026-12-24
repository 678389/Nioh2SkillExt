#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$GameDir,
    [Parameter(Mandatory)][string]$OutDir,
    [string]$Python = 'python.exe',
    [string]$Loader,
    [switch]$Player,
    [switch]$Test,
    [switch]$Development
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
$PSNativeCommandUseErrorActionPreference=$true
$repo = $PSScriptRoot
if (!$IsWindows -or ![Environment]::Is64BitProcess) { throw 'Use Windows x64 PowerShell 7.' }
if ($Development -and $Player) { throw 'Player packages require the unmodified release build.' }
if ($Player -and !$Loader) { throw 'Specify -Loader with the original Ultimate ASI Loader 9.7.0 x64 DLL.' }
if ($Loader -and !$Player) { throw '-Loader is for -Player only.' }
$game = (Get-Item -LiteralPath $GameDir).FullName
$pythonExe = (Get-Command -Name $Python -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
$out = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutDir)
if ($Loader) { $Loader = (Get-Item -LiteralPath $Loader).FullName }
$targets = Import-Csv -LiteralPath "$repo\data\files.csv"
function Invoke-ReleaseStep([string]$File, [string[]]$Options) {
    & $File @Options
    if ($LASTEXITCODE -ne 0) { throw "$File exited with status $LASTEXITCODE" }
}
function Confirm-Input([string]$Path, $Row) {
    $file = Get-Item -LiteralPath $Path
    if ($file.LinkType -or $file.Length -ne [long]$Row.size -or
        (Get-FileHash -LiteralPath $file.FullName).Hash -ne $Row.sha256) { throw "Unexpected input $Path" }
}
foreach ($row in $targets) {
    if ($row.kind -eq 'input') { Confirm-Input "$game\$($row.path)" $row }
    if ($row.kind -eq 'loader' -and $Player) { Confirm-Input $Loader $row }
}
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
if ($env:VSCMD_ARG_TGT_ARCH -notin 'x64','amd64') {
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (!$vs) { throw 'No Visual Studio installation with x64 C++ tools.' }
    & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
}
foreach ($tool in 'cl.exe','link.exe','ml64.exe','rc.exe') {[void](Get-Command $tool -CommandType Application)}
"MSVC $env:VCToolsVersion / Windows SDK $env:WindowsSDKVersion"
$create = @'
from pathlib import Path
import sys
if sys.version_info < (3,11):
    raise SystemExit('Use Python 3.11 or later')
out, game, repo = (Path(p).resolve() for p in sys.argv[1:])
if out.is_relative_to(game) or out.is_relative_to(repo):
    raise SystemExit('Choose a new output directory outside the game and source trees')
if out.exists() or out.is_symlink() or not out.parent.is_dir():
    raise SystemExit('Choose a new output path under an existing directory')
out.mkdir(exist_ok=False)
'@
Invoke-ReleaseStep $pythonExe @('-I','-B','-X','utf8','-c',$create,$out,$game,$repo)
"Output $out"
if ($Test) {
    Invoke-ReleaseStep $pythonExe @('-I','-B','-X','utf8','-m','unittest','discover','-s',"$repo\tests",'-p','test_archive.py','-v')
}
Invoke-ReleaseStep $pythonExe @('-I','-B','-X','utf8',"$repo\tools\verify_archive.py",
    '--source',"$game\archive",'--out',"$out\archive")
$archive="$out\archive\archive_00.lnk"
$bin=New-Item -ItemType Directory -Path "$out\plugins"
foreach ($module in '01_Hook23','02_PoolPatch','03_07_Runtime') {
    $dir=(New-Item -ItemType Directory -Path "$out\$module").FullName
    $options=@{OutDir=$dir; Test=$Test}
    if ($module -eq '01_Hook23') {
        $options.Archive=$archive
        $options.Python=$pythonExe
        $options.Development=$Development
    }
    & "$repo\src\$module\build.ps1" @options
    foreach ($asi in Get-ChildItem -LiteralPath $dir -File -Filter '*.asi') {
        [IO.File]::Copy($asi.FullName, "$bin\$($asi.Name)", $false)
    }
}
if (@(Get-ChildItem -LiteralPath $bin.FullName -Filter '*.asi').Count -ne 7) {throw 'Expected seven plugins.'}
foreach ($row in $targets | Where-Object kind -eq 'output') {
    if ($row.path -like '*.asi') {
        if (!$Development) {Confirm-Input "$bin\$($row.path)" $row}
    } elseif ($row.path -like 'mods/*') {
        Confirm-Input "$out\archive\$(Split-Path -Leaf $row.path)" $row
    } else {Confirm-Input "$repo\config\$($row.path)" $row}
}
if ($Development) { 'Local development binaries only. Release hash check skipped for plugins.'; return }
'PASS all seven plugins, three configs and three archives match the release.'
if (!$Player) { return }

$work="$out\builder"
$packageDir="$out\player"
$src="$repo\src\Builder"
Invoke-ReleaseStep $pythonExe @('-I','-B','-X','utf8',"$repo\tools\player_inputs.py",
    '--plugins',$bin.FullName,'--archive',$archive,'--work',$work,'--player',$packageDir,'--loader',$Loader)
Push-Location -LiteralPath $work
try {
    Invoke-ReleaseStep rc.exe @('/nologo','/fo','builder.res',"$src\builder.rc")
    Invoke-ReleaseStep cl.exe @('/nologo','/std:c++20','/EHsc','/utf-8','/W4','/WX','/O2','/MT','/permissive-',
        '/DUNICODE','/D_UNICODE','/DWIN32_LEAN_AND_MEAN','/DNOMINMAX','/I.',"$src\archive.cpp",
        "$src\io.cpp","$src\main.cpp",'builder.res','user32.lib','ole32.lib','shell32.lib','comdlg32.lib',
        'bcrypt.lib','/link','/Brepro','/SUBSYSTEM:WINDOWS','/DEPENDENTLOADFLAG:0x800',
        '/OUT:..\player\Nioh2SkillExt-Builder.exe')
} finally {Pop-Location}
Invoke-ReleaseStep $pythonExe @('-I','-B','-X','utf8',"$repo\tools\package.py",'--player',$packageDir,'--game',$game)
if ($Test) {
    Invoke-ReleaseStep $pythonExe @('-I','-B','-X','utf8',"$repo\tests\player.py",'--zip',"$out\Nioh2SkillExt-v1.1.0-r2.zip",'--game',$game)
}
