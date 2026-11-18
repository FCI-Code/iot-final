@echo off
chcp 65001 >nul
echo ============================================
echo   Estacao de Monitoramento de Cajueiros
echo ============================================
"%USERPROFILE%\esp\tools\py311-rtos\Scripts\python.exe" "%~dp0ver-estacao.py" COM11
pause
