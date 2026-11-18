@echo off
rem Compila, grava o firmware da estacao na placa e abre o monitor.
rem Como a placa e compartilhada, sempre regrava: nao importa o que estava nela.
rem Uso: dois cliques, ou "apresentar.bat COM5" para outra porta.
setlocal
chcp 65001 >nul
cd /d "%~dp0.."

rem ---- Ajuste aqui se o seu ambiente for diferente ----
set "PORTA=COM11"
if not "%~1"=="" set "PORTA=%~1"
set "PY=%USERPROFILE%\esp\tools\py311-rtos\Scripts\python.exe"
if not defined IDF_PATH set "IDF_PATH=%USERPROFILE%\esp\ESP8266_RTOS_SDK"
rem Pasta de build curta: caminho longo quebra o build no Windows
set "BUILD=%SystemDrive%\b8266-estacao"
rem ------------------------------------------------------

echo ============================================
echo   Estacao de Monitoramento de Cajueiros
echo   1. compilar  2. gravar na %PORTA%  3. monitor
echo ============================================

if not exist "%PY%" (
  echo [ERRO] Python do SDK nao encontrado em:
  echo        %PY%
  echo        Ajuste a linha "set PY=" no inicio deste arquivo.
  goto :fim
)
if not exist "%IDF_PATH%\tools\idf.py" (
  echo [ERRO] ESP8266_RTOS_SDK nao encontrado em:
  echo        %IDF_PATH%
  echo        Defina IDF_PATH ou ajuste a linha "set IDF_PATH=" deste arquivo.
  goto :fim
)
where xtensa-lx106-elf-gcc >nul 2>nul
if errorlevel 1 (
  echo [ERRO] Compilador xtensa-lx106-elf-gcc nao esta no PATH.
  echo        Rode este .bat pelo mesmo terminal em que voce usa o idf.py.
  goto :fim
)

echo.
echo Compilando e gravando...
"%PY%" "%IDF_PATH%\tools\idf.py" -B "%BUILD%" -p %PORTA% flash
if errorlevel 1 (
  echo.
  echo [ERRO] Nao foi possivel compilar ou gravar. Confira:
  echo   - se a placa esta ligada na USB e se a porta e mesmo %PORTA%
  echo     ^(Gerenciador de Dispositivos ^> Portas COM e LPT^)
  echo   - se nenhum outro monitor serial esta aberto na %PORTA%
  goto :fim
)

echo.
echo Gravado. Abrindo o monitor (reinicia a placa para mostrar as primeiras leituras)...
"%PY%" "%~dp0ver-estacao.py" %PORTA% --reiniciar

:fim
echo.
pause
