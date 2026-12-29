@echo off
chcp 65001 >nul
rem EdgeDockC 一键编译脚本（MinGW-w64 / gcc）
rem 用法：双击本文件，或在本目录执行 build.cmd
rem 产物：build\EdgeDockC.exe

set GCC=gcc
if exist "D:\c-huanjing\mingw64\bin\gcc.exe" set GCC=D:\c-huanjing\mingw64\bin\gcc.exe
set WINDRES=windres
if exist "D:\c-huanjing\mingw64\bin\windres.exe" set WINDRES=D:\c-huanjing\mingw64\bin\windres.exe

if not exist build mkdir build

if exist build\res.o goto :compile

echo [1/2] 生成资源目标文件 build\res.o
"%WINDRES%" -I. res.rc -o build\res.o
if errorlevel 1 (
    echo [ERROR] windres 生成资源失败，请检查 res.rc 与 EdgeDockC.ico
    pause
    exit /b 1
)

:compile
echo [2/2] 编译主程序
"%GCC%" -O2 -Wall -municode -mwindows -DUNICODE -D_UNICODE ^
  main.c draw.c config.c bg.c editdlg.c settings.c build\res.o ^
  -o build\EdgeDockC.exe ^
  -lgdi32 -luser32 -lcomctl32 -lshlwapi -lole32 -luuid -lshell32 ^
  -lcomdlg32 -lmsimg32 -ladvapi32 -lwinmm -lpdh -liphlpapi ^
  -lgdiplus -lwindowscodecs -luxtheme -ldwmapi -static-libgcc

if errorlevel 1 (
    echo [ERROR] 编译失败
    pause
    exit /b 1
)

echo [OK] 已生成 build\EdgeDockC.exe
pause
