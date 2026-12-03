@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist tests\host-build mkdir tests\host-build
cl /nologo /std:c++17 /EHsc /I main\display /I main\protocols /Fotests\host-build\ /Fetests\host-build\speaker_palette_test.exe tools\test_speaker_palette.cc
if errorlevel 1 exit /b 1
tests\host-build\speaker_palette_test.exe
exit /b %ERRORLEVEL%
