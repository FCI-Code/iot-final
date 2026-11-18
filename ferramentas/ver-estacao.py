"""Mostra o log da estação com o horário do PC em cada linha.

uso: python ver-estacao.py [PORTA]   (padrão COM11). Para sair: Ctrl + C
"""
import re
import sys
import time

import serial

porta = sys.argv[1] if len(sys.argv) > 1 else 'COM11'
s = serial.Serial()
s.port, s.baudrate, s.timeout = porta, 115200, 1
s.dtr = s.rts = False  # abre sem reiniciar a placa
s.open()
print(f'Lendo {porta}. Para sair: Ctrl + C\n')
try:
    while True:
        linha = s.readline().decode('utf-8', 'replace')
        linha = re.sub(r'\x1b\[[0-9;]*m', '', linha).strip()  # tira as cores do log
        if linha:
            print(time.strftime('%d/%m/%Y %H:%M:%S'), linha, flush=True)
except KeyboardInterrupt:
    pass
