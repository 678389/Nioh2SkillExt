#requires -Version 7.2
# Run inside an x64 VS Developer PowerShell session.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$OutDir,
    [switch]$Test
)
Set-StrictMode -Version Latest
$ErrorActionPreference='Stop'
if (![IO.Path]::IsPathFullyQualified($OutDir)) {throw 'An absolute output path is required.'}
$folder=Get-Item -LiteralPath $OutDir -Force
if ($folder -isnot [IO.DirectoryInfo] -or $folder.LinkType -or (Get-ChildItem -LiteralPath $folder.FullName -Force)) {
    throw 'Use an existing empty output directory.'
}
$out=$folder.FullName
$src=$PSScriptRoot
$repo=(Get-Item -LiteralPath $src).Parent.Parent.FullName
$mh=Join-Path $repo 'third_party\minhook'
$tests=Join-Path $src 'tests'
if ($env:VSCMD_ARG_TGT_ARCH -notin 'x64','amd64') {throw 'Use an x64 VS Developer PowerShell session.'}
foreach($tool in 'cl.exe','ml64.exe') {[void](Get-Command $tool -CommandType Application)}
$common=@('/nologo','/utf-8','/O2','/MT','/GS-','/W3','/DWIN32_LEAN_AND_MEAN')
$include=@("/I$mh\include","/I$mh\src","/I$mh\src\hde")
$libs=@("$mh\src\hook.c","$mh\src\trampoline.c","$mh\src\buffer.c","$mh\src\hde\hde64.c")
$modules=[ordered]@{
    '03_Menu'='Nioh2Menu_v2'
    '04_Redirect'='Nioh2Redirect'
    '05_StancePatch'='Nioh2StancePatch_v2'
    '06_PoolFix'='Nioh2PoolFix'
    '07_LexRedirect'='Nioh2LexRedirect'
}
function Invoke-Tool([string]$Program,[string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {throw "$Program returned $LASTEXITCODE"}
}
function Invoke-TestCase([string]$Name,[string[]]$Arguments,[string]$Prefix=$Name) {
    & ".\$Name.exe" @Arguments > "$Prefix.txt"
    if ($LASTEXITCODE -ne 0) {throw "$Name returned $LASTEXITCODE, see $Prefix.txt"}
    $match=Select-String -LiteralPath "$Prefix.txt" -Pattern 'PASS \d+ / FAIL 0\b'
    if (!$match) {throw "Missing PASS summary in $Prefix.txt"}
    "$Prefix $($match[-1].Matches[0].Value)"
}
function Build-Menu {
    $flags=$common+$include
    Invoke-Tool ml64.exe @('/nologo','/c','/Folabel_stub.obj',"$dir\label_stub.asm")
    Invoke-Tool cl.exe ($flags+@('/LD',"$dir\Nioh2Menu.c",'label_stub.obj')+$libs+$link)
    if (!$Test) {return}
    $unit="$tests\Menu"
    Invoke-Tool ml64.exe @('/nologo','/c','/Fofake_native.obj',"$unit\test_hook.asm")
    $flags+=@('/DNIOH2MENU_SELFTEST',"/I$dir")
    Invoke-Tool cl.exe ($flags+@('/c',"$dir\Nioh2Menu.c"))
    $obj=@('label_stub.obj','hook.obj','trampoline.obj','buffer.obj','hde64.obj')
    foreach ($case in 'test_menu','test_hook','test_gate') {
        $extra=$obj+@('Nioh2Menu.obj')
        if ($case -eq 'test_hook') {$extra+='fake_native.obj'}
        Invoke-Tool cl.exe ($flags+@("$unit\$case.c")+$extra+@("/Fe:$case.exe"))
        Invoke-TestCase $case @()
    }
    Invoke-Tool cl.exe ($flags+@('/DMENU_LOG1',"$unit\edges.c")+$obj+@('/Fe:edges.exe'))
    Invoke-Tool '.\edges.exe' @()
}
function Build-Redirect {
    $flags=$common+$include+@('/DRD_WITH_MINHOOK')
    Invoke-Tool cl.exe ($flags+@('/LD',"$dir\redirect.c")+$libs+$link)
    if (!$Test) {return}
    $unit="$tests\Redirect"
    foreach($case in 'redirect_test','asi_host','exit_host'){
        Invoke-Tool cl.exe ($common+@("/I$dir","$unit\$case.c","/Fe:$case.exe",'/link','/Brepro'))
    }
    Invoke-TestCase 'redirect_test' @()
    foreach($mode in 'full','miss','zero','nodata','partial1','partial2','off','no2') {
        Invoke-TestCase 'asi_host' @($asi,$mode) "asi_host-$mode"
    }
    Invoke-Tool cl.exe ($flags+@("/I$dir",'/DRD_FIXED_TEST=1',"$unit\detach_test.c")+$libs+@('/Fe:detach_test.exe','/link','/Brepro'))
    foreach($mode in 'paths','later','unmapped','busy','no-log','explicit','protect-fail') {
        Invoke-Tool '.\detach_test.exe' @($mode)
        if($mode -notin 'paths','no-log') {
            $summary=[bool](Select-String -LiteralPath 'branch.txt' -SimpleMatch 'REDIRECT 汇总')
            if ($summary -eq ($mode -eq 'busy')) {throw "Incorrect summary: $mode"}
        }
    }
    foreach($mode in 'normal','locked') {
        Invoke-Tool '.\exit_host.exe' @($mode)
        if(!(Select-String -LiteralPath 'Nioh2SkillExt.log' -SimpleMatch 'REDIRECT 汇总 命中=1/1/1 来源 W=1 A=1 2=1 未命中=0')) {
            throw "Incorrect exit summary: $mode"
        }
    }
    Invoke-Tool cl.exe ($common+@('/LD',"$unit\witness.c",'/link','/Brepro','/OUT:witness.dll'))
    foreach($order in 'before','after') {
        $expected=if ($order -eq 'before') {'MMM,VVV'} else {'VVV,VVV'}
        [IO.File]::WriteAllText((Join-Path $work 'witness.txt'),'pending')
        Invoke-Tool '.\exit_host.exe' @($order)
        $observed=(Get-Content -LiteralPath 'witness.txt') -join ','
        if ($observed -cne $expected) {throw "Witness $order got $observed"}
        "PASS witness $order $observed"
    }
}
function Build-Stance {
    $flags=$common+@('/std:c11','/D_CRT_SECURE_NO_WARNINGS')
    $units=@('rp_asi','rp_flush','rp_log','rp_mem','rp_chain','rp_cfg','rp_watch') | ForEach-Object {"$dir\$_.c"}
    Invoke-Tool cl.exe ($flags+@('/LD')+$units+$link)
    if ($Test) {
        Invoke-Tool cl.exe ($flags+@("/I$dir","$tests\Stance\stance.c",'rp_flush.obj','rp_cfg.obj','rp_log.obj','/Fe:stance.exe'))
        Invoke-Tool '.\stance.exe' @()
    }
}
function Build-Guard([string]$Key) {
    $shared="/I$src\GuardCommon"
    $flags=@('/nologo','/utf-8','/LD','/O2','/GS-','/DNDEBUG','/Oi-','/W4','/WX','/std:c11',$shared)
    Invoke-Tool cl.exe ($flags+@("$dir\$Key.c",'/link','/MACHINE:X64','/NODEFAULTLIB','/ENTRY:DllMain','kernel32.lib','/Brepro',"/OUT:$asi"))
    if ($Test) {
        Invoke-Tool cl.exe @('/nologo','/utf-8','/std:c11','/MT','/O2','/W4','/WX',$shared,"/D$($Key.ToUpperInvariant())_TEST","$tests\Guard\host.c","/Fe:$Key-lab.exe")
        Invoke-Tool ".\$Key-lab.exe" @("$work\$asi")
    }
}
$oldTemp=$env:TEMP
$oldTmp=$env:TMP
try {
    foreach ($key in $modules.Keys) {
        $dir=Join-Path $src $key
        $name=$modules[$key]
        $asi="$name.asi"
        $link=@('/link',"/OUT:$asi","/PDB:$name.pdb",'/Brepro')
        $work=[IO.Directory]::CreateDirectory("$out\obj\$key").FullName
        $env:TEMP=$env:TMP=$work
        Push-Location -LiteralPath $work
        try {
            switch ($key) {
                '03_Menu' {Build-Menu}
                '04_Redirect' {Build-Redirect}
                '05_StancePatch' {Build-Stance}
                '06_PoolFix' {Build-Guard pool}
                '07_LexRedirect' {Build-Guard lex}
            }
            if (!(Get-Item -LiteralPath $asi).Length) {throw "Missing $asi"}
            "$key $( (Get-FileHash -LiteralPath $asi).Hash )"
        } finally {Pop-Location}
    }
    foreach ($key in $modules.Keys) {
        $asi=$modules[$key]+'.asi'
        [IO.File]::Move("$out\obj\$key\$asi","$out\$asi")
    }
} finally {
    $env:TEMP=$oldTemp
    $env:TMP=$oldTmp
}
