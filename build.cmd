@echo off
rem Builds x64\Release\Plugins\MarketPricer\MarketPricer.dll. The intermediate files go to %TEMP%: this folder may lie too deep for them.
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
set CL=/MP
msbuild "%~dp0MarketPricer.sln" -m -nologo -v:m -p:Configuration=Release -p:Platform=x64 -p:IntDir=%TEMP%\mpobj\
