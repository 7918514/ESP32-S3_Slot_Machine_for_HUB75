@echo off
setlocal

rem ==== Пути ==== C:\Users\<ваше_имя>\AppData\Local\arduino
set "ARDUINO_DIR=%LOCALAPPDATA%\arduino"
set "CORES_DIR=%ARDUINO_DIR%\cores"
set "SKETCHES_DIR=%ARDUINO_DIR%\sketches"

rem ==== Самозапуск в свёрнутом виде ====
if not defined IS_MINIMIZED (
    set "IS_MINIMIZED=1"
    start "" /min "%~dpnx0" %*
    exit
)

rem ==== Удаляем целевые папки ====
rd /s /q "%CORES_DIR%"    >nul 2>&1
rd /s /q "%SKETCHES_DIR%" >nul 2>&1

rem ==== Создаём целевые папки ====
mkdir "%CORES_DIR%"    >nul 2>&1
mkdir "%SKETCHES_DIR%" >nul 2>&1

exit