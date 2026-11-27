@echo off
rem Builds the host tests of the C core with MSVC (Visual Studio 2022 Community). Usage: build_host.bat <test name>
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
cd /d "%~dp0..\.."
if not exist tests\host\out mkdir tests\host\out
cl /nologo /O2 /W3 /wd4996 /D_CRT_SECURE_NO_WARNINGS /Fo:tests\host\out\ /Fe:tests\host\out\%1.exe tests\host\%1.c app\source\core\*.c
