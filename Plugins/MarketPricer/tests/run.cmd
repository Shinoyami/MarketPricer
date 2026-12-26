@echo off
rem run.cmd <stats.json> <fetch.json> <items.json> [listed weapons.json] [listed weapons.json]
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
cl /nologo /O2 /std:c++20 /EHsc /utf-8 /W4 /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /I "%~dp0..\lib" /Fo"%TEMP%\mp_tests.obj" /Fe"%TEMP%\mp_tests.exe" "%~dp0tests.cpp" user32.lib || exit /b 1
"%TEMP%\mp_tests.exe" "%~1" "%~2" "%~dp0..\data\bases.txt" "%~3" %4 %5
