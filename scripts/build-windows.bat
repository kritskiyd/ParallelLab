@echo off
setlocal
set "MODE=%~1"
if "%MODE%"=="" set "MODE=release"
if not "%MODE%"=="release" if not "%MODE%"=="debug" exit /b 2
where qmake >nul 2>nul || (echo Add the Qt MinGW kit bin directory to PATH. & exit /b 1)
where mingw32-make >nul 2>nul || (echo Add the matching MinGW bin directory to PATH. & exit /b 1)
set "ROOT=%~dp0.."
if not exist "%ROOT%\build\%MODE%" mkdir "%ROOT%\build\%MODE%"
pushd "%ROOT%\build\%MODE%"
if "%MODE%"=="release" (qmake "..\..\ParallelLab.pro" CONFIG+=release CONFIG-=debug) else (qmake "..\..\ParallelLab.pro" CONFIG+=debug CONFIG-=release)
if errorlevel 1 (popd & exit /b 1)
mingw32-make -j4
set "RESULT=%ERRORLEVEL%"
popd
exit /b %RESULT%
