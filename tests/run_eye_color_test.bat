@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist tests\host-build mkdir tests\host-build
cl /nologo /std:c++17 /EHsc /I main\display /Fotests\host-build\ /Fetests\host-build\eye_color_test.exe tests\eye_color_test.cc main\display\eye_color.cc
if errorlevel 1 exit /b 1
tests\host-build\eye_color_test.exe
exit /b %ERRORLEVEL%
