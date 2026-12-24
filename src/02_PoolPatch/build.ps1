#requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$OutDir,
    [switch]$Test
)
$ErrorActionPreference='Stop'
if (![IO.Path]::IsPathFullyQualified($OutDir)) { throw 'OutDir 需要绝对路径。' }
$out=Get-Item -LiteralPath $OutDir -Force
if (!$out.PSIsContainer -or $out.LinkType -or (Get-ChildItem -LiteralPath $out.FullName -Force)) {
    throw 'OutDir 必须是已存在的空目录。'
}
$src=$PSScriptRoot
if ($out.FullName.StartsWith($src+'\',[StringComparison]::OrdinalIgnoreCase)) { throw '请选择模块源码目录之外的输出路径。' }
$mh=(Resolve-Path -LiteralPath "$src\..\..\third_party\minhook").Path
$work=(New-Item -ItemType Directory -Path (Join-Path $out.FullName 'obj')).FullName
function Invoke-PoolBuildStep([string]$Program,[string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program 失败，退出码 $LASTEXITCODE" }
}
$priorTemp,$priorTmp=$env:TEMP,$env:TMP
$env:TEMP=$env:TMP=$work
Push-Location -LiteralPath $work
try {
    $flags=@('/nologo','/utf-8','/O2','/MT','/GS-','/W3','/DWIN32_LEAN_AND_MEAN','/DNIOH2_INP_WITH_MINHOOK',
             "/I$src","/I$src\whitelist_mod","/I$mh\include","/I$mh\src","/I$mh\src\hde")
    Invoke-PoolBuildStep ml64.exe @('/nologo','/c','/Fopool_stub.obj',"$src\pool_stub.asm")
    Invoke-PoolBuildStep ml64.exe @('/nologo','/c','/Fohint.obj',"$src\hint.asm")
    Invoke-PoolBuildStep cl.exe ($flags + @('/c',"$src\focus.c","$src\install.c","$src\handler.c",
        "$src\whitelist_mod\wl.c","$src\inpatch.c","$mh\src\buffer.c","$mh\src\hook.c",
        "$mh\src\trampoline.c","$mh\src\hde\hde64.c"))
    Invoke-PoolBuildStep cl.exe ($flags + @('/DWL_INIT_LEN=270u','/c',"$src\pool_module.c","$src\ni5_data.c",
        "$src\wl_scope5.c","$src\wl_all.c","$src\whitelist_data.c","$src\wl_scope_table.c"))
    $tables=@('handler.obj','wl.obj','whitelist_data.obj','wl_all.obj','wl_scope_table.obj','wl_scope5.obj','ni5_data.obj')
    $hooks=@('hook.obj','buffer.obj','trampoline.obj','hde64.obj')
    $name='Nioh2PoolPatch_v6.asi'
    Invoke-PoolBuildStep link.exe (@('/nologo','/DLL','/Brepro',"/OUT:$name",'pool_module.obj','focus.obj',
        'install.obj','hint.obj','pool_stub.obj','inpatch.obj') + $hooks + $tables)
    if ($Test) {
        Invoke-PoolBuildStep cl.exe ($flags + @('/c',"$src\tests\test_focus.c","$src\tests\test_pool.c"))
        Invoke-PoolBuildStep link.exe (@('/nologo','/Brepro','/OUT:test_pool.exe','test_pool.obj',
            'test_focus.obj','focus.obj','pool_stub.obj') + $hooks + $tables)
        Invoke-PoolBuildStep '.\test_pool.exe' @()
    }
    $target=Join-Path $out.FullName $name
    $hash=(Get-FileHash -LiteralPath $name).Hash
    Move-Item -LiteralPath $name -Destination $target
    if ((Get-FileHash -LiteralPath $target).Hash -ne $hash) { throw '输出校验失败。' }
    Write-Output "$hash  $target"
} finally {
    Pop-Location
    $env:TEMP,$env:TMP=$priorTemp,$priorTmp
}
