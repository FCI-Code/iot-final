"""Mostra o log da estação com o horário do PC em cada linha.

uso: python ver-estacao.py [PORTA] [--reiniciar]   (padrão COM11). Para sair: Ctrl + C
  --reiniciar  reinicia a placa ao abrir, para ver as primeiras leituras
"""
import re
import sys
import time

AVISO_ILEGIVEL = """
==================================================================
 [AVISO] Os dados chegam ilegíveis: a placa parece ter OUTRO
 firmware gravado (com outra velocidade serial). Grave o da
 estação com ferramentas\\apresentar.bat ou:
   idf.py -p {porta} flash
==================================================================
"""
LINHAS_RUINS_SEGUIDAS = 5  # o boot da ESP sempre solta 1–2 linhas de lixo; mais que isso é firmware errado


def ilegivel(texto):
    """True se a maior parte do texto não for caractere imprimível."""
    if len(texto) < 4:
        return False
    bons = sum(1 for c in texto if c.isprintable() and c != '�')
    return bons / len(texto) < 0.7


def main():
    import serial

    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    porta = args[0] if args else 'COM11'

    s = serial.Serial()
    s.port, s.baudrate, s.timeout = porta, 115200, 1
    s.dtr = s.rts = False  # abre sem reiniciar a placa
    try:
        s.open()
    except serial.SerialException as e:
        print(f'[ERRO] Não foi possível abrir a {porta}: {e}\n')
        print('  - Se diz "acesso negado", outro programa está usando a porta: feche o outro')
        print('    monitor (idf.py monitor, Arduino IDE, outra janela deste .bat) e tente de novo.')
        print('  - Se diz que o arquivo não foi encontrado, a placa está em outra porta: veja no')
        print('    Gerenciador de Dispositivos > Portas (COM e LPT).')
        sys.exit(1)

    if '--reiniciar' in sys.argv:
        s.rts = True  # EN em nível baixo
        time.sleep(0.1)
        s.rts = False

    print(f'Lendo {porta}. Para sair: Ctrl + C\n')
    ruins = 0
    avisou = False
    try:
        while True:
            linha = s.readline().decode('utf-8', 'replace')
            linha = re.sub(r'\x1b\[[0-9;]*m', '', linha).strip()  # tira as cores do log
            if not linha:
                continue
            ruins = ruins + 1 if ilegivel(linha) else 0
            print(time.strftime('%d/%m/%Y %H:%M:%S'), linha, flush=True)
            if ruins >= LINHAS_RUINS_SEGUIDAS and not avisou:
                print(AVISO_ILEGIVEL.format(porta=porta), flush=True)
                avisou = True
    except KeyboardInterrupt:
        pass


if __name__ == '__main__':
    main()
