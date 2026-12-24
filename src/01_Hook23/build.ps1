#requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string]$OutDir,
    [Parameter(Mandatory)] [string]$Archive,
    [Parameter(Mandatory)] [string]$Python,
    [switch]$Test,
    [switch]$Development
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$root = $PSScriptRoot
$minhook = (Resolve-Path -LiteralPath "$root\..\..\third_party\minhook").Path
foreach ($path in $OutDir, $Archive, $Python) {
    if (![IO.Path]::IsPathFullyQualified($path)) { throw "Expected absolute path: $path" }
}
$dir = Get-Item -LiteralPath $OutDir -Force
if (!$dir.PSIsContainer -or $dir.LinkType -or (Get-ChildItem -LiteralPath $dir.FullName -Force)) {
    throw 'OutDir must be an existing, empty directory.'
}
if ($dir.FullName.StartsWith("$root\", [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Keep build files outside the source directory.'
}
if (!(Test-Path -LiteralPath $Python -PathType Leaf) -or !(Test-Path -LiteralPath $Archive -PathType Leaf)) {
    throw 'Python and Archive must be files.'
}
foreach ($name in 'cl.exe','link.exe','ml64.exe') {
    [void](Get-Command $name -CommandType Application)
}
# Also handle native failures on PowerShell 7.0-7.2.
function Assert-Hook23ToolSuccess {
    if ($LASTEXITCODE -ne 0) { throw "Hook23 build tool exited with code $LASTEXITCODE" }
}
foreach ($name in 'next.inc','rules.inc','quake.inc') {
    if (Test-Path -LiteralPath "$root\$name") { throw "Unexpected local include: $name" }
}
$tables = Join-Path $dir.FullName 'generated'
$objects = Join-Path $dir.FullName 'objects'
[void][IO.Directory]::CreateDirectory($tables)
[void][IO.Directory]::CreateDirectory($objects)
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
Push-Location -LiteralPath $objects
try {
    $env:TEMP = '.'
    $env:TMP = '.'
    & $Python -I -B -X utf8 "$root\prepare.py" $Archive $tables
    Assert-Hook23ToolSuccess
    & ml64.exe /nologo /c /Fohook1_stub.obj "$root\ni_stub.asm"
    Assert-Hook23ToolSuccess
    & ml64.exe /nologo /c /Fohook2_stub.obj "$root\hook2_stub.asm"
    Assert-Hook23ToolSuccess

    $flags = @('/nologo', '/utf-8', '/std:c11', '/O2', '/MT', '/GS-', '/W3', '/DWIN32_LEAN_AND_MEAN',
        '/D_CRT_SECURE_NO_WARNINGS', '/DK23_NO_DIAG', "/I$root", "/I$minhook\include",
        "/I$minhook\src", "/I$minhook\src\hde", "/I$tables", '/DNI2')
    # input.c includes hook1.c through ni2_base.inc.
    $shared = @("$root\input.c", "$root\hook2.c", "$root\hook3.c", "$root\tls.c", "$root\k23_glue.c", "$root\k23_relay.c")
    $libs = @("$minhook\src\hook.c", "$minhook\src\trampoline.c", "$minhook\src\buffer.c", "$minhook\src\hde\hde64.c")
    $hooks = @('hook1_stub.obj', 'hook2_stub.obj', 'input.obj', 'hook2.obj', 'hook3.obj', 'tls.obj', 'k23_glue.obj', 'k23_relay.obj')
    if ($Test) {
        $tests = @("$root\tests\test_hook23.c", "$root\tests\suite_hook1.c", "$root\tests\suite_hook2.c",
            "$root\tests\suite_hook3.c", "$root\tests\test_k23_joint.c", "$root\tests\suite_relay.c")
        & cl.exe @flags /c @shared @tests
        Assert-Hook23ToolSuccess
        & link.exe /nologo /Brepro /OUT:legacy.exe @hooks test_hook23.obj suite_hook1.obj suite_hook2.obj suite_hook3.obj test_k23_joint.obj suite_relay.obj
        Assert-Hook23ToolSuccess
        & .\legacy.exe > .\legacy.log
        Assert-Hook23ToolSuccess
        $result = Select-String -LiteralPath .\legacy.log -Pattern 'TOTAL +: PASS 819 / FAIL 0'
        if (!$result) { throw 'Unexpected regression totals. See objects\legacy.log' }
        $result.Line
    }

    $prod = $flags + @('/DHOOK2_WITH_MINHOOK', '/DDSH_BUILD_INSTALL', '/c')
    & cl.exe @prod @shared @libs "$root\merged_asi.c"
    Assert-Hook23ToolSuccess
    $obj = $hooks + @('hook.obj', 'trampoline.obj', 'buffer.obj', 'hde64.obj')
    if ($Test) {
        # The test adapter includes hook2.c. Never link it into the ASI.
        & cl.exe @prod "$root\tests\bridge.c" "$root\tests\prod_test.c"
        Assert-Hook23ToolSuccess
        $testObj = $obj | Where-Object { $_ -ne 'hook2.obj' }
        & link.exe /nologo /Brepro /OUT:unwind.exe prod_test.obj bridge.obj @testObj
        Assert-Hook23ToolSuccess
        & .\unwind.exe
        Assert-Hook23ToolSuccess
    }
    & link.exe /nologo /Brepro /DLL /OUT:..\Nioh2Hook23.asi merged_asi.obj @obj
    Assert-Hook23ToolSuccess
    $hash = (Get-FileHash -LiteralPath '..\Nioh2Hook23.asi').Hash
    "Nioh2Hook23.asi SHA256 $hash"
    if (!$Development -and $hash -ne '2C8810318AA0D85E3D01DC3C01BC066B77F6D28B8F60A0532838028573F7C24D') {
        throw 'Unexpected release binary. Check the compiler, SDK and source versions.'
    }
} finally {
    Pop-Location
    $env:TEMP = $oldTemp
    $env:TMP = $oldTmp
}
