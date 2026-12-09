@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist tests\host-build mkdir tests\host-build
cl /nologo /std:c++17 /EHsc /I main\boards\puppy /Fotests\host-build\ /Fetests\host-build\rig_blocks_conformance_test.exe tests\rig_blocks_conformance_test.cc main\boards\puppy\rig_module.cc main\boards\puppy\rig_safety.cc main\boards\puppy\rig_py.cc main\boards\puppy\rig_files.cc main\boards\puppy\rig_repl.cc main\boards\puppy\dog_move.cc
if errorlevel 1 exit /b 1
tests\host-build\rig_blocks_conformance_test.exe
if errorlevel 1 exit /b 1
python tests\rig_blocks_extract_test.py
exit /b %ERRORLEVEL%
