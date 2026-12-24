@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Offline source check for v1.1.0-r2. Run neither copy of the builder.
set "SRC=%~dp0"
set "NAME=Nioh2SkillExt-Builder.exe"
set "REF=%SRC%..\%NAME%"
set "PIN=9F737FE84AA44FC2650493EEDAE7ACC2E16449A1CDF0C6126DF9295AD78C9865"
set "V=14.51.36231"
set "K=10.0.26100.0"
set "SYS=%SystemRoot%\System32"
set "FINDER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "KIT=%ProgramFiles(x86)%\Windows Kits\10"
set "CODE=2"
set "ERRORLEVEL="
set "ENTERED="
set "VC="
set "CL="
set "_CL_="
set "LINK="
set "_LINK_="
set "LIBPATH="
set "PATH=%SYS%;%SystemRoot%"
echo Nioh2SkillExt v1.1.0-r2 - local compiler check
echo The supplied program and the rebuilt program are never launched.
if not exist "%REF%" goto missing
if not exist "%FINDER%" goto tools
if not defined TEMP goto failed
set "OUT=%TEMP%\Nioh2SkillExt-check-%RANDOM%-%RANDOM%"
mkdir "%OUT%" || goto failed
pushd "%OUT%" || goto failed
set "ENTERED=1"
echo Work folder: "%OUT%"

"%FINDER%" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath > vs.txt
if not "%errorlevel%"=="0" goto tools
for /f "usebackq delims=" %%D in ("vs.txt") do if not defined VC if exist "%%D\VC\Tools\MSVC\%V%\bin\Hostx64\x64\cl.exe" set "VC=%%D\VC\Tools\MSVC\%V%"
if not defined VC goto tools
set "BIN=%VC%\bin\Hostx64\x64"
set "SDK=%KIT%\bin\%K%\x64"
if not exist "%SDK%\rc.exe" goto tools
set "PATH=%BIN%;%SDK%;%SYS%;%SystemRoot%"
set "INCLUDE=%VC%\include;%KIT%\Include\%K%\ucrt;%KIT%\Include\%K%\shared;%KIT%\Include\%K%\um;%KIT%\Include\%K%\winrt;%KIT%\Include\%K%\cppwinrt"
set "LIB=%VC%\lib\x64;%KIT%\Lib\%K%\ucrt\x64;%KIT%\Lib\%K%\um\x64"
echo Using MSVC %V% and Windows SDK %K%.
rem Only the eight named inputs enter the clean work folder.
for %%F in (archive.cpp archive.h archive.recipe builder.rc inputs.h io.cpp io.h main.cpp) do (
    copy /b "%SRC%%%F" "%%F" >nul || goto failed
)
"%SDK%\rc.exe" /nologo /fo builder.res builder.rc
if not "%errorlevel%"=="0" goto failed
"%BIN%\cl.exe" /nologo /std:c++20 /EHsc /utf-8 /W4 /WX /O2 /MT /permissive- ^
 /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /I. ^
 archive.cpp io.cpp main.cpp builder.res ^
 user32.lib ole32.lib shell32.lib comdlg32.lib bcrypt.lib ^
 /link /Brepro /SUBSYSTEM:WINDOWS /DEPENDENTLOADFLAG:0x800 /OUT:%NAME%
if not "%errorlevel%"=="0" goto failed

echo Expected SHA-256: %PIN%
"%SYS%\certutil.exe" -hashfile "%REF%" SHA256 > supplied.txt
if not "%errorlevel%"=="0" goto failed
"%SYS%\certutil.exe" -hashfile "%NAME%" SHA256 > rebuilt.txt
if not "%errorlevel%"=="0" goto failed
rem Accept one line of 64 hex digits and CRLF from each hash report.
for %%G in (supplied rebuilt) do (
    "%SYS%\findstr.exe" /i /r /x "[0-9a-f][0-9a-f]*" %%G.txt > %%G.sha || goto failed
)
for %%F in (supplied.sha rebuilt.sha) do if not "%%~zF"=="66" goto failed
echo Supplied:
type supplied.sha
echo Rebuilt:
type rebuilt.sha
"%SYS%\fc.exe" /b "%REF%" "%NAME%" >nul
if "%errorlevel%"=="1" goto mismatch
if not "%errorlevel%"=="0" goto failed
"%SYS%\findstr.exe" /i /x /l /c:"%PIN%" supplied.sha >nul
if "%errorlevel%"=="1" goto mismatch
if not "%errorlevel%"=="0" goto failed
"%SYS%\findstr.exe" /i /x /l /c:"%PIN%" rebuilt.sha >nul
if "%errorlevel%"=="1" goto mismatch
if not "%errorlevel%"=="0" goto failed
echo PASS - byte-for-byte identical. Both SHA-256 values match the release.
echo This checks build identity only. It is not a malware scan.
set "CODE=0"
goto done

:missing
echo ERROR - put BuilderSource beside the v1.1.0 builder in the extracted package.
goto done
:tools
echo UNVERIFIED - MSVC %V% x64 and Windows SDK %K% are required.
echo No software will be downloaded or installed.
goto done
:failed
echo UNVERIFIED - compilation or a local file operation failed.
goto done
:mismatch
echo MISMATCH - do not run this copy. Check the download, source and tool versions.
set "CODE=1"
:done
if defined ENTERED popd
if /i not "%~1"=="--batch" pause
exit /b %CODE%
