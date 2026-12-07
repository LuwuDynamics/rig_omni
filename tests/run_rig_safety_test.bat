@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist tests\host-build mkdir tests\host-build
cl /nologo /std:c++17 /EHsc /I main\boards\puppy /Fotests\host-build\ /Fetests\host-build\rig_safety_test_run.exe tests\rig_safety_test.cc main\boards\puppy\rig_safety.cc main\boards\puppy\rig_module.cc main\boards\puppy\rig_py.cc main\boards\puppy\dog_move.cc
if errorlevel 1 exit /b 1
tests\host-build\rig_safety_test_run.exe
exit /b %ERRORLEVEL%
