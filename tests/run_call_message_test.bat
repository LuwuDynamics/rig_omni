@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist tests\host-build mkdir tests\host-build
cl /nologo /std:c++17 /EHsc /I main /I main\protocols /Fotests\host-build\ /Fetests\host-build\call_message_test.exe tests\call_message_test.cc main\protocols\call_message.cc
if errorlevel 1 exit /b 1
tests\host-build\call_message_test.exe
exit /b %ERRORLEVEL%
