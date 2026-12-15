@echo off
setlocal
call "%PUMP_QNX_ENV%" >nul
@echo off
if errorlevel 1 exit /b 1
pushd "%~dp0"
if errorlevel 1 exit /b 1
qcc -Vgcc_ntox86_64 -std=c11 -O2 -Wall -Wextra -Werror -o "%PUMP_QNX_OUT%\boundary" "boundary-tests\boundary.c"
if errorlevel 1 exit /b 1
qcc -Vgcc_ntox86_64 -std=c11 -O2 -Wall -Wextra -Werror -o "%PUMP_QNX_OUT%\history" "event-history\history.c"
exit /b %ERRORLEVEL%
