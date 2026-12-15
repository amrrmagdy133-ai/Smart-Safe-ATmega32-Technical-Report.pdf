/*
 * Smart Safe - Password + Voice-ID door lock
 * MCU   : ATmega32 @ 8 MHz (external crystal)
 * Course: EEC 214 Microprocessor - Higher Technological Institute
 *
 * Pin map
 *   PB0-PB3 : keypad rows    (inputs, internal pull-ups)
 *   PB4-PB7 : keypad columns (driven low one at a time)
 *   PC0/PC1 : I2C SCL/SDA -> 16x2 LCD with PCF8574 backpack
 *   PD0/PD1 : UART RXD/TXD (voice module / Virtual Terminal, 9600 8N1)
 *   PD5     : OC1A -> servo signal (Timer1 fast PWM, 50 Hz)
 *   PA0     : buzzer      (active HIGH)
 *   PA1     : green LED   (active HIGH)
 *   PA2     : red LED     (active HIGH)
 *
 * Build:
 *   avr-gcc -mmcu=atmega32 -DF_CPU=8000000UL -Os -o Smart_Safe.elf Smart_Safe.c
 *   avr-objcopy -O ihex Smart_Safe.elf Smart_Safe.hex
 */

#ifndef F_CPU
#define F_CPU 8000000UL
#endif

#include <avr/io.h>
#include <util/delay.h>
#include <stdint.h>

/* ------------------------------------------------------------------ */
/*  Settings (change everything here)                                  */
/* ------------------------------------------------------------------ */
#define PASSWORD        "1234"      /* password digits                  */
#define PASS_LEN        4           /* number of digits                 */
#define VOICE_OK        '1'         /* byte that means "voice accepted" */
#define MAX_TRIES       3           /* total failures before the alarm  */

#define VOICE_TIMEOUT_MS  10000     /* wait for the voice answer        */
#define OPEN_TIME_MS      5000      /* servo stays open                 */
#define ALARM_TIME_MS     5000      /* buzzer + red LED                 */

#define SERVO_LOCK      1000        /* pulse width in us (locked)       */
#define SERVO_OPEN      2000        /* pulse width in us (open)         */

#define LCD_ADDR        0x4E        /* 8-bit form (0x27 << 1); try 0x7E */

/* Indicators on PORTA */
#define BUZZER   PA0
#define LED_GRN  PA1
#define LED_RED  PA2

/* ------------------------------------------------------------------ */
/*  TWI (I2C master)                                                   */
/* ------------------------------------------------------------------ */
static void twi_init(void)
{
    TWSR = 0x00;                    /* prescaler = 1                    */
    TWBR = 32;                      /* SCL = 8 MHz / (16 + 2*32) = 100k */
    TWCR = (1 << TWEN);
}

static void twi_start(void)
{
    TWCR = (1 << TWINT) | (1 << TWSTA) | (1 << TWEN);
    while (!(TWCR & (1 << TWINT)));
}

static void twi_write(uint8_t data)
{
    TWDR = data;
    TWCR = (1 << TWINT) | (1 << TWEN);
    while (!(TWCR & (1 << TWINT)));
}

static void twi_stop(void)
{
    TWCR = (1 << TWINT) | (1 << TWSTO) | (1 << TWEN);
}

/* ------------------------------------------------------------------ */
/*  LCD 16x2 (HD44780, 4-bit mode through PCF8574)                     */
/*  PCF8574 bits: P0=RS P1=RW P2=EN P3=Backlight P4..P7=D4..D7         */
/* ------------------------------------------------------------------ */
#define LCD_RS  0x01
#define LCD_EN  0x04
#define LCD_BL  0x08

static void lcd_expander(uint8_t v)
{
    twi_start();
    twi_write(LCD_ADDR);
    twi_write(v);
    twi_stop();
}

static void lcd_nibble(uint8_t nib, uint8_t rs)
{
    uint8_t v = (nib & 0xF0) | LCD_BL | rs;
    lcd_expander(v | LCD_EN);
    _delay_us(2);
    lcd_expander(v);
    _delay_us(50);
}

static void lcd_byte(uint8_t b, uint8_t rs)
{
    lcd_nibble(b & 0xF0, rs);           /* high nibble first */
    lcd_nibble((b << 4) & 0xF0, rs);    /* then low nibble   */
}

static void lcd_cmd(uint8_t c)
{
    lcd_byte(c, 0);
    if (c <= 0x03) _delay_ms(2);        /* clear / home are slow */
}

static void lcd_data(char c)
{
    lcd_byte((uint8_t)c, LCD_RS);
}

static void lcd_init(void)
{
    _delay_ms(50);
    lcd_nibble(0x30, 0); _delay_ms(5);
    lcd_nibble(0x30, 0); _delay_us(150);
    lcd_nibble(0x30, 0); _delay_us(150);
    lcd_nibble(0x20, 0);                /* switch to 4-bit mode */
    lcd_cmd(0x28);                      /* 2 lines, 5x8 font    */
    lcd_cmd(0x0C);                      /* display on, no cursor*/
    lcd_cmd(0x06);                      /* entry mode: increment*/
    lcd_cmd(0x01);                      /* clear                */
}

/* line: 0 or 1, col: 0..15 */
static void lcd_line(uint8_t line, uint8_t col)
{
    lcd_cmd(0x80 | ((line ? 0x40 : 0x00) + col));
}

static void lcd_print(const char *s)
{
    while (*s) lcd_data(*s++);
}

static void lcd_clear(void)
{
    lcd_cmd(0x01);
}

/* ------------------------------------------------------------------ */
/*  Keypad 4x4 (calculator style as in Proteus)                        */
/* ------------------------------------------------------------------ */
static const char KEYMAP[4][4] = {
    { '7', '8', '9', '/' },     /* row A (PB0) */
    { '4', '5', '6', '*' },     /* row B (PB1) */
    { '1', '2', '3', '-' },     /* row C (PB2) */
    { 'C', '0', '=', '+' }      /* row D (PB3) */
};

static void key_init(void)
{
    DDRB  = 0xF0;               /* PB4-PB7 outputs (columns), PB0-PB3 inputs (rows) */
    PORTB = 0xFF;               /* columns high, row pull-ups on */
}

/* Returns the pressed key, or 0 if none. Includes 20 ms debounce. */
static char key_scan(void)
{
    for (uint8_t col = 0; col < 4; col++) {
        PORTB = 0xFF & ~(1 << (col + 4));       /* drive one column low */
        _delay_us(5);
        uint8_t rows = PINB & 0x0F;
        if (rows != 0x0F) {
            _delay_ms(20);                      /* debounce */
            rows = PINB & 0x0F;
            if (rows != 0x0F) {
                for (uint8_t row = 0; row < 4; row++) {
                    if (!(rows & (1 << row))) {
                        char k = KEYMAP[row][col];
                        PORTB = 0xFF;
                        return k;
                    }
                }
            }
        }
    }
    PORTB = 0xFF;
    return 0;
}

/* Waits for a key press, then waits for its release. */
static char key_wait(void)
{
    char k;
    while ((k = key_scan()) == 0);
    while (key_scan() != 0);                    /* wait for release */
    return k;
}

/* ------------------------------------------------------------------ */
/*  UART (voice module / Virtual Terminal)                             */
/* ------------------------------------------------------------------ */
static void uart_init(void)
{
    uint16_t ubrr = (F_CPU / 16UL / 9600UL) - 1;    /* = 51 at 8 MHz */
    UBRRH = (uint8_t)(ubrr >> 8);
    UBRRL = (uint8_t)ubrr;
    UCSRB = (1 << RXEN) | (1 << TXEN);
    UCSRC = (1 << URSEL) | (1 << UCSZ1) | (1 << UCSZ0);   /* 8N1 */
}

static void uart_flush(void)
{
    uint8_t dummy;
    while (UCSRA & (1 << RXC)) dummy = UDR;
    (void)dummy;
}

/* Returns the received byte, or -1 on time-out. */
static int16_t uart_wait(uint16_t timeout_ms)
{
    while (timeout_ms--) {
        if (UCSRA & (1 << RXC)) return UDR;
        _delay_ms(1);
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/*  Servo (Timer1, fast PWM mode 14, prescaler 8 -> 1 us per tick)     */
/* ------------------------------------------------------------------ */
static void servo_init(void)
{
    DDRD  |= (1 << PD5);                                    /* OC1A */
    TCCR1A = (1 << COM1A1) | (1 << WGM11);
    TCCR1B = (1 << WGM13) | (1 << WGM12) | (1 << CS11);
    ICR1   = 19999;                                         /* 20 ms period */
    OCR1A  = SERVO_LOCK;
}

/* _delay_ms needs a compile-time constant, so use a small helper. */
static void delay_ms_var(uint16_t ms)
{
    while (ms--) _delay_ms(1);
}

/* ------------------------------------------------------------------ */
/*  Logic                                                              */
/* ------------------------------------------------------------------ */
static uint8_t tries = 0;           /* failures of either check */

static void indicators_off(void)
{
    PORTA &= ~((1 << BUZZER) | (1 << LED_GRN) | (1 << LED_RED));
}

static void grant(void)
{
    lcd_clear();
    lcd_line(0, 0);
    lcd_print("Access Granted");
    PORTA |= (1 << LED_GRN);
    OCR1A = SERVO_OPEN;
    delay_ms_var(OPEN_TIME_MS);
    OCR1A = SERVO_LOCK;
    PORTA &= ~(1 << LED_GRN);
    tries = 0;                      /* a success clears the counter */
}

static void alarm(void)
{
    lcd_clear();
    lcd_line(0, 0);
    lcd_print("ACCESS DENIED");
    PORTA |= (1 << LED_RED) | (1 << BUZZER);
    delay_ms_var(ALARM_TIME_MS);
    PORTA &= ~((1 << LED_RED) | (1 << BUZZER));
    tries = 0;                      /* back to the password screen */
}

/* reason: text for line 1 ("Wrong Password" or "Voice Rejected") */
static void fail(const char *reason)
{
    tries++;
    if (tries >= MAX_TRIES) {
        alarm();
        return;
    }
    lcd_clear();
    lcd_line(0, 0);
    lcd_print(reason);
    lcd_line(1, 0);
    lcd_print("Tries left: ");
    lcd_data('0' + (MAX_TRIES - tries));
    _delay_ms(2000);
}

/* Reads the password with asterisks. Returns 1 if it matches. */
static uint8_t read_password(void)
{
    char buf[PASS_LEN];
    uint8_t n = 0;

    lcd_clear();
    lcd_line(0, 0);
    lcd_print("Enter Password:");
    lcd_line(1, 0);

    for (;;) {
        char k = key_wait();

        if (k == 'C') {                         /* clear */
            n = 0;
            lcd_line(1, 0);
            lcd_print("                ");
            lcd_line(1, 0);
        } else if (k == '=') {                  /* confirm */
            if (n != PASS_LEN) return 0;
            const char *pw = PASSWORD;
            for (uint8_t i = 0; i < PASS_LEN; i++)
                if (buf[i] != pw[i]) return 0;
            return 1;
        } else if (k >= '0' && k <= '9') {      /* digit */
            if (n < PASS_LEN) {
                buf[n++] = k;
                lcd_data('*');
            }
        }
    }
}

int main(void)
{
    DDRA  |= (1 << BUZZER) | (1 << LED_GRN) | (1 << LED_RED);
    indicators_off();

    key_init();
    twi_init();
    uart_init();
    servo_init();
    lcd_init();

    for (;;) {
        /* Step 1: password */
        if (!read_password()) {
            fail("Wrong Password");
            continue;
        }

        /* Step 2: voice ID */
        lcd_clear();
        lcd_line(0, 0);
        lcd_print("Say Voice ID...");
        uart_flush();
        int16_t v = uart_wait(VOICE_TIMEOUT_MS);

        if (v == VOICE_OK) {
            grant();
        } else {
            fail("Voice Rejected");             /* wrong byte or time-out */
        }
    }
}
