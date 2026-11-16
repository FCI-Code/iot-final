@echo off
chcp 65001 >nul
echo ============================================
echo   Estacao de Monitoramento de Cajueiros
echo   Leituras a cada 5 s. Para sair: Ctrl + ]
echo ============================================
"%USERPROFILE%\esp\tools\py311-rtos\Scripts\python.exe" -m serial.tools.miniterm --raw --eol LF COM11 115200
pause
