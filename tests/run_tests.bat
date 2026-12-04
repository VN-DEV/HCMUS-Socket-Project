@echo off
setlocal

set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo [ERROR] Visual Studio 2022 vcvars64.bat not found at %VCVARS%
    exit /b 1
)

call "%VCVARS%" >nul
if not exist "%TEMP%\hcmus_test_objs" mkdir "%TEMP%\hcmus_test_objs"

cl /nologo /std:c++17 /W4 /EHsc /DNOMINMAX /I "%~dp0..\src" ^
   "%~dp0test_network_and_chat.cpp" ^
   "%~dp0..\src\protocol\Protocol.cpp" ^
   "%~dp0..\src\network\TcpServer.cpp" ^
   "%~dp0..\src\network\TcpConnection.cpp" ^
   "%~dp0..\src\chat\ChatManager.cpp" ^
   ws2_32.lib ^
   /Fe"%TEMP%\hcmus_test_objs\test_network_and_chat.exe" ^
   /Fo"%TEMP%\hcmus_test_objs\"

if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

"%TEMP%\hcmus_test_objs\test_network_and_chat.exe"
exit /b %ERRORLEVEL%
