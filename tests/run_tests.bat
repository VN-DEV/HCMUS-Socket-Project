@echo off
setlocal

if exist "C:\msys64\ucrt64\bin" (
    set "PATH=C:\msys64\ucrt64\bin;%PATH%"
)

if not exist "%TEMP%\hcmus_test_objs" mkdir "%TEMP%\hcmus_test_objs"

where g++ >nul 2>&1
if %ERRORLEVEL% equ 0 goto :run_gpp
goto :run_msvc

:run_gpp
echo [INFO] Compiling tests with g++ MSYS2 UCRT64...
g++ -std=c++17 -Wall -Wextra -DNOMINMAX -I "%~dp0..\src" ^
    "%~dp0test_network_and_chat.cpp" ^
    "%~dp0..\src\protocol\Protocol.cpp" ^
    "%~dp0..\src\network\UdpDiscovery.cpp" ^
    "%~dp0..\src\network\TcpServer.cpp" ^
    "%~dp0..\src\network\TcpConnection.cpp" ^
    "%~dp0..\src\chat\ChatManager.cpp" ^
    -lws2_32 -o "%TEMP%\hcmus_test_objs\test_network_and_chat.exe"
if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%
"%TEMP%\hcmus_test_objs\test_network_and_chat.exe"
exit /b %ERRORLEVEL%

:run_msvc
set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not exist "%VCVARS%" (
    echo [ERROR] Neither g++ MSYS2 UCRT64 nor Visual Studio 2022 vcvars64.bat was found.
    exit /b 1
)

call "%VCVARS%" >nul
cl /nologo /std:c++17 /utf-8 /W4 /EHsc /DNOMINMAX /I "%~dp0..\src" ^
   "%~dp0test_network_and_chat.cpp" ^
   "%~dp0..\src\protocol\Protocol.cpp" ^
   "%~dp0..\src\network\UdpDiscovery.cpp" ^
   "%~dp0..\src\network\TcpServer.cpp" ^
   "%~dp0..\src\network\TcpConnection.cpp" ^
   "%~dp0..\src\chat\ChatManager.cpp" ^
   ws2_32.lib ^
   /Fe"%TEMP%\hcmus_test_objs\test_network_and_chat.exe" ^
   /Fo"%TEMP%\hcmus_test_objs\"

if %ERRORLEVEL% neq 0 exit /b %ERRORLEVEL%

"%TEMP%\hcmus_test_objs\test_network_and_chat.exe"
exit /b %ERRORLEVEL%
