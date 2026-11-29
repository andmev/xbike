#!/usr/bin/python3
"""The Arduino "1200 bps touch" from macOS, standard library only (no pyserial).

usage: usb_touch.py <port>

Opens the serial port, sets 1200 baud, raises DTR, then drops DTR and closes. A debug or bench build of the
Xbike firmware (CONFIG_XBIKE_USB_BOOTLOADER_TOUCH) sees that and restarts into the UF2 bootloader.
Exit code 0 when the sequence was sent, 1 when the port could not be opened or configured.
"""
import fcntl
import os
import sys
import termios
import time

TIOCMBIS = getattr(termios, "TIOCMBIS", 0x8004746C)  # macOS values as the fallback
TIOCMBIC = getattr(termios, "TIOCMBIC", 0x8004746B)
TIOCM_DTR = getattr(termios, "TIOCM_DTR", 0x002)


def touch(port: str, settle_s: float = 0.4) -> None:
    fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        attrs = termios.tcgetattr(fd)
        attrs[4] = attrs[5] = termios.B1200  # ispeed, ospeed
        termios.tcsetattr(fd, termios.TCSANOW, attrs)
        time.sleep(settle_s)  # the device polls the line state a few times a second
        for req in (TIOCMBIS, TIOCMBIC):  # DTR up, then down
            try:
                fcntl.ioctl(fd, req, TIOCM_DTR.to_bytes(4, "little"))
            except OSError:
                pass  # a pseudo terminal (tests) may not implement modem lines
            time.sleep(settle_s)
    finally:
        os.close(fd)


def main(argv) -> int:
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    try:
        touch(argv[1])
    except (OSError, termios.error) as e:
        print("usb_touch: cannot touch %s: %s" % (argv[1], e), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
