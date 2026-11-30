#!/usr/bin/env python3
"""Terminal serial simple para probar el eco del ATmega328P.

Uso:
    python3 terminal_serial.py                    # /dev/ttyUSB0 a 9600
    python3 terminal_serial.py -p /dev/ttyUSB1 -b 9600
    python3 terminal_serial.py --test             # prueba automática de eco

Instalar dependencia:  sudo apt install python3-serial   (o: pip install pyserial)
Salir: Ctrl+C
"""
import argparse
import sys
import threading
import time

import serial


def lector(ser, activo):
    """Hilo que imprime todo lo que llega del micro."""
    while activo.is_set():
        try:
            datos = ser.read(ser.in_waiting or 1)
        except serial.SerialException:
            break
        if datos:
            sys.stdout.write(datos.decode("utf-8", errors="replace"))
            sys.stdout.flush()


def modo_interactivo(ser):
    activo = threading.Event()
    activo.set()
    hilo = threading.Thread(target=lector, args=(ser, activo), daemon=True)
    hilo.start()
    print(f"Conectado a {ser.port} @ {ser.baudrate}. Escribe y presiona Enter (Ctrl+C para salir).")
    try:
        while True:
            linea = input()
            ser.write((linea + "\n").encode())
    except (KeyboardInterrupt, EOFError):
        print("\nCerrando...")
    finally:
        activo.clear()
        hilo.join(timeout=1)


def modo_prueba(ser):
    """Envía bytes y verifica que regresen iguales."""
    mensaje = b"Hola ATmega328P 0123456789"
    ser.reset_input_buffer()
    ser.write(mensaje)
    time.sleep(0.3)
    recibido = ser.read(len(mensaje))
    print(f"Enviado : {mensaje!r}")
    print(f"Recibido: {recibido!r}")
    print("ECO OK" if recibido == mensaje else "ECO FALLO")
    return recibido == mensaje


def main():
    ap = argparse.ArgumentParser(description="Terminal serial para prueba de eco")
    ap.add_argument("-p", "--puerto", default="/dev/ttyUSB0")
    ap.add_argument("-b", "--baudios", type=int, default=9600)
    ap.add_argument("--test", action="store_true", help="prueba automática de eco")
    args = ap.parse_args()

    try:
        ser = serial.Serial(args.puerto, args.baudios, bytesize=8,
                            parity=serial.PARITY_NONE, stopbits=1, timeout=0.1)
    except serial.SerialException as e:
        sys.exit(f"No se pudo abrir {args.puerto}: {e}")

    with ser:
        time.sleep(0.2)
        if args.test:
            sys.exit(0 if modo_prueba(ser) else 1)
        modo_interactivo(ser)


if __name__ == "__main__":
    main()
