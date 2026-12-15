# Smart Safe – Password and Voice-ID Door Lock (ATmega32)

A low-cost two-factor safe built around an **ATmega32** microcontroller.
The safe opens only after two checks: a **password** typed on a 4x4 keypad, followed by a **voice ID**.
Messages are shown on a 16x2 LCD connected through I2C.

> **EEC 214 – Microprocessor** | Higher Technological Institute – Electrical Engineering Department (Electronics and Communications Eng.)
> Supervisor: **Dr. Mohamed Torad** | Group 1 | Academic Year 2026-2027

---

## Features

- Password entry from a 4x4 keypad, digits hidden with `*` on the LCD
- Voice ID check over UART (9600 baud) after a correct password
- **3 attempts** in total (one shared counter for password and voice failures)
- **Success:** green LED on + servo opens the lock for 5 s, then locks again
- **3 failures:** red LED on + buzzer alarm for 5 s, "ACCESS DENIED"
- 10 s time-out for the voice step (counts as a failed attempt)
- All settings (password, voice byte, timings, servo pulses, LCD address) in one place at the top of the firmware

## Repository Contents

| File | Description |
| --- | --- |
| `Smart Safe ATmega32 Technical Report.pdf` | Full technical report: design, wiring, simulation, testing |
| `Smart_Safe.c` | Firmware in C for avr-gcc |
| `README.md` | This file |

## Hardware

| Component | Function | ATmega32 pin | Notes |
| --- | --- | --- | --- |
| ATmega32 (U1) | Main controller | – | DIP-40, 5 V logic, 8 MHz |
| Crystal X1 + C1, C2 | Clock source | XTAL1 (13), XTAL2 (12) | 8 MHz with two 33 pF capacitors to ground |
| R1 10 kΩ | Reset pull-up | RESET (9) | Connected to +5 V |
| Keypad 4x4 | Password entry | PB0–PB3 rows, PB4–PB7 columns | Row pull-ups enabled in software |
| LCD 16x2 + I2C (JHD-2X16-I2C) | Messages | PC0 (SCL), PC1 (SDA) | R2, R3 = 4.7 kΩ pull-ups to +5 V |
| Voice module / Virtual Terminal | Voice ID | PD0 (RXD), PD1 (TXD) | 9600 baud, TX of module to RXD of MCU |
| Servo motor | Lock mechanism | PD5 (OC1A) | 50 Hz PWM, own 5 V supply |
| Green LED + R4 330 Ω | Access granted | PA1 | Active HIGH |
| Red LED + R5 330 Ω | Access denied | PA2 | Active HIGH |
| Buzzer | Alarm | PA0 | Active HIGH |

### Power and safety rules

- Feed the servo from its **own 5 V supply**, never from a microcontroller pin.
- Connect all grounds together (MCU, servo supply, LCD, voice module).
- Place 100 nF decoupling capacitors near VCC and AVCC.
- The I2C lines need the 4.7 kΩ pull-ups, otherwise the LCD will not respond.
- Program the clock fuses for an external crystal (`CKSEL = 1111`) before using 8 MHz timing and the UART.

## How It Works

```
Enter Password  ──wrong──►  Tries left ──(3rd failure)──► ACCESS DENIED (red LED + buzzer 5 s)
      │ correct
      ▼
Say Voice ID...  ──wrong / time-out (10 s)──►  Tries left ──(3rd failure)──► ACCESS DENIED
      │ correct
      ▼
Access Granted (green LED, servo open 5 s, then locked, counter cleared)
```

| State | LCD message | LEDs | Servo | Buzzer |
| --- | --- | --- | --- | --- |
| Waiting for password | Enter Password: (asterisks) | Off | Locked | Off |
| Wrong password / voice | Wrong Password or Voice Rejected + Tries left | Off | Locked | Off |
| Waiting for voice ID | Say Voice ID... | Off | Locked | Off |
| Access granted | Access Granted | Green on | Open for 5 s | Off |
| Access denied (3 failures) | ACCESS DENIED | Red on | Locked | On for 5 s |

### Keypad map

| Row / Column | 1 | 2 | 3 | 4 |
| --- | --- | --- | --- | --- |
| A | 7 | 8 | 9 | / |
| B | 4 | 5 | 6 | * |
| C | 1 | 2 | 3 | - |
| D | C (clear) | 0 | = (enter) | + |

Only digits, `C` (clear) and `=` (confirm) are used for the password.

## Simulation (Proteus)

The circuit was tested in Proteus before building. A **Virtual Terminal** on PD0/PD1 plays the role of the voice module:
type **`1`** for *voice accepted*; any other character means *voice rejected*.
On real hardware, connect a voice recognition module (for example the Elechouse Voice Recognition Module V3) to the same UART pins.

> The voice module recognises trained commands. It is a convenient second factor, but it is not a full biometric speaker-verification system.

## Build and Flash

```bash
avr-gcc -mmcu=atmega32 -DF_CPU=8000000UL -Os -o Smart_Safe.elf Smart_Safe.c
avr-objcopy -O ihex Smart_Safe.elf Smart_Safe.hex

# Flash with avrdude (change the programmer to match yours)
avrdude -c usbasp -p m32 -U flash:w:Smart_Safe.hex
```

For Proteus: double-click the ATmega32, load `Smart_Safe.hex` as the program file and set the clock frequency to 8 MHz.

## Configuration

| What | Where in `Smart_Safe.c` |
| --- | --- |
| Password and length | `PASSWORD`, `PASS_LEN` |
| Voice byte | `VOICE_OK` |
| Number of attempts | `MAX_TRIES` |
| Timings | `VOICE_TIMEOUT_MS`, `OPEN_TIME_MS`, `ALARM_TIME_MS` |
| Servo angles | `SERVO_LOCK`, `SERVO_OPEN` (1000–2000 µs) |
| LCD I2C address | `LCD_ADDR` (`0x4E` or `0x7E`) |

## Test Cases

| No. | Test | Procedure | Expected result |
| --- | --- | --- | --- |
| 1 | Start-up | Power on | "Enter Password:"; servo locked; LEDs and buzzer off |
| 2 | Keypad | Press 1, 2, 3, 4 | Four asterisks appear; `C` clears them |
| 3 | Correct password and voice | Enter 1234, press `=`, send `1` | Green LED on, servo opens for 5 s, then locks |
| 4 | Wrong password | Enter 1111, press `=` | "Wrong Password" and "Tries left: 2" |
| 5 | Wrong voice | Correct password, send `0` | "Voice Rejected", attempts counter increases |
| 6 | Voice time-out | Correct password, wait 10 s | Counts as a failed attempt |
| 7 | Three failures | Fail any combination three times | Red LED and buzzer for 5 s, "ACCESS DENIED" |
| 8 | Counter reset | Open the safe correctly after one failure | Next failure shows "Tries left: 2" again |

## Troubleshooting

- **LCD stays blank:** change `LCD_ADDR` (`0x4E` / `0x7E`) and check the 4.7 kΩ pull-ups R2 and R3.
- **Garbled UART characters:** the clock fuses or `F_CPU` do not match the crystal.
- **Wrong characters from the keypad:** check the row/column order against the keypad map above.
- **Servo does not move far enough:** adjust `SERVO_LOCK` and `SERVO_OPEN`.

## Possible Improvements

- Store the password in EEPROM and add a menu to change it from the keypad
- Short lock-out (for example 30 s) after the alarm
- Fingerprint sensor as a third factor
- Log failed attempts in EEPROM and send an alert through a GSM or Wi-Fi module
- Replace the Virtual Terminal with the serial protocol of the real voice module

## Team Members

- Abdulrahman Mohamed Abdou
- Eslam Elsayed Ali Mohamed
- Omar Mohamed Helmy
- Amr Magdy Mohamed

## References

1. Microchip (Atmel), *ATmega32(L) 8-bit AVR Microcontroller Datasheet*
2. NXP Semiconductors, *PCF8574 Remote 8-bit I/O Expander for I2C-bus Datasheet*
3. Elechouse, *Voice Recognition Module V3 User Manual*
4. TowerPro, *SG90 Micro Servo Datasheet*
5. Hitachi, *HD44780U Dot Matrix LCD Controller/Driver Datasheet*
