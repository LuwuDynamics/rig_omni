@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist tests\host-build mkdir tests\host-build
cl /nologo /std:c++17 /EHsc /I main\boards\puppy /Fotests\host-build\ /Fetests\host-build\dog_move_test.exe tests\dog_move_test.cc main\boards\puppy\dog_move.cc
if errorlevel 1 exit /b 1
tests\host-build\dog_move_test.exe
exit /b %ERRORLEVEL%
