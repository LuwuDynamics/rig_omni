@echo off
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if errorlevel 1 exit /b 1
if not exist tests\host-build mkdir tests\host-build
cl /nologo /std:c++17 /EHsc /I main\boards\common /Fotests\host-build\ /Fetests\host-build\blufi_ota_url_test.exe tests\blufi_ota_url_test.cc main\boards\common\blufi_ota_url.cc
if errorlevel 1 exit /b 1
tests\host-build\blufi_ota_url_test.exe
exit /b %ERRORLEVEL%
