#define F_CPU 16000000UL
#define ECO_LOCAL 0

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/pgmspace.h>
#include <stdint.h>

#define BAUD      9600UL
#define UBRR_VAL  ((F_CPU / (16UL * BAUD)) - 1UL)

#define MAX_LEN   80
#define RPN_MAX   80
#define OPS_MAX   32
#define VAL_MAX   20

enum {
    E_OK = 0,
    E_CHAR,
    E_PAREN,
    E_DIV0,
    E_STACK,
    E_SYNTAX,
    E_RANGE
};

static uint8_t rpn_tipo[RPN_MAX];
static int32_t rpn_val[RPN_MAX];
static uint8_t rpn_n;

static char op_pila[OPS_MAX];
static uint8_t op_n;

static int32_t val_pila[VAL_MAX];
static uint8_t val_n;

static uint8_t prec(char op)
{
    switch (op) {
        case '+': case '-': return 1;
        case '*': case '/': return 2;
        case '~':           return 3;
        default:            return 0;
    }
}

static uint8_t rpn_push_num(int32_t v)
{
    if (rpn_n >= RPN_MAX) return E_STACK;

    rpn_tipo[rpn_n] = 0;
    rpn_val[rpn_n]  = v;
    rpn_n++;

    return E_OK;
}

static uint8_t rpn_push_op(char op)
{
    if (rpn_n >= RPN_MAX) return E_STACK;

    rpn_tipo[rpn_n] = (uint8_t)op;
    rpn_n++;

    return E_OK;
}

static uint8_t op_push(char op)
{
    if (op_n >= OPS_MAX) return E_STACK;

    op_pila[op_n++] = op;

    return E_OK;
}

static uint8_t a_rpn(const char *s)
{
    uint8_t esperando_operando = 1;
    uint8_t e;

    rpn_n = 0;
    op_n  = 0;

    while (*s) {
        char c = *s;

        if (c == ' ' || c == '\t') { s++; continue; }

        if (c >= '0' && c <= '9') {
            int32_t v = 0;

            if (!esperando_operando) return E_SYNTAX;

            while (*s >= '0' && *s <= '9') {
                int32_t d = *s - '0';

                if (v > (INT32_MAX - d) / 10) return E_RANGE;

                v = v * 10 + d;
                s++;
            }

            e = rpn_push_num(v);
            if (e) return e;

            esperando_operando = 0;
            continue;
        }

        if (c == '(') {
            if (!esperando_operando) return E_SYNTAX;

            e = op_push('(');
            if (e) return e;

        } else if (c == ')') {
            uint8_t i = op_n;

            while (i && op_pila[i - 1] != '(') i--;

            if (i == 0) return E_PAREN;

            if (esperando_operando) return E_SYNTAX;

            while (op_pila[op_n - 1] != '(') {
                e = rpn_push_op(op_pila[--op_n]);
                if (e) return e;
            }

            op_n--;
            esperando_operando = 0;

        } else if (c == '+' || c == '-' || c == '*' || c == '/') {

            if (esperando_operando) {

                if (c == '-') {
                    e = op_push('~');
                    if (e) return e;

                } else if (c != '+') {
                    return E_SYNTAX;
                }

            } else {

                while (op_n && op_pila[op_n - 1] != '(' &&
                       prec(op_pila[op_n - 1]) >= prec(c)) {

                    e = rpn_push_op(op_pila[--op_n]);
                    if (e) return e;
                }

                e = op_push(c);
                if (e) return e;

                esperando_operando = 1;
            }

        } else {
            return E_CHAR;
        }

        s++;
    }

    for (uint8_t i = 0; i < op_n; i++)
        if (op_pila[i] == '(') return E_PAREN;

    if (esperando_operando) return E_SYNTAX;

    while (op_n) {
        e = rpn_push_op(op_pila[--op_n]);
        if (e) return e;
    }

    return E_OK;
}

static uint8_t evaluar(int32_t *res)
{
    val_n = 0;

    for (uint8_t i = 0; i < rpn_n; i++) {
        uint8_t t = rpn_tipo[i];

        if (t == 0) {
            if (val_n >= VAL_MAX) return E_STACK;

            val_pila[val_n++] = rpn_val[i];

        } else if (t == '~') {
            if (val_n < 1) return E_SYNTAX;

            if (val_pila[val_n - 1] == INT32_MIN) return E_RANGE;

            val_pila[val_n - 1] = -val_pila[val_n - 1];

        } else {
            int32_t a, b, r;

            if (val_n < 2) return E_SYNTAX;

            b = val_pila[--val_n];
            a = val_pila[val_n - 1];

            switch (t) {

                case '+':
                    if (__builtin_add_overflow(a, b, &r)) return E_RANGE;
                    break;

                case '-':
                    if (__builtin_sub_overflow(a, b, &r)) return E_RANGE;
                    break;

                case '*':
                    if (__builtin_mul_overflow(a, b, &r)) return E_RANGE;
                    break;

                default:
                    if (b == 0) return E_DIV0;

                    if (a == INT32_MIN && b == -1) return E_RANGE;

                    r = a / b;
                    break;
            }

            val_pila[val_n - 1] = r;
        }
    }

    if (val_n != 1) return E_SYNTAX;

    *res = val_pila[0];

    return E_OK;
}

static uint8_t calcular(const char *s, int32_t *res)
{
    uint8_t e = a_rpn(s);

    if (e) return e;

    return evaluar(res);
}

#define RX_BUF_SIZE 128

static volatile uint8_t rx_buf[RX_BUF_SIZE];
static volatile uint8_t rx_head;
static volatile uint8_t rx_tail;
static volatile uint8_t rx_overflow;

static void uart_init(void)
{
    UCSR0A = 0;

    UBRR0H = (uint8_t)(UBRR_VAL >> 8);
    UBRR0L = (uint8_t)(UBRR_VAL);

    UCSR0B = (1 << RXEN0) | (1 << TXEN0) | (1 << RXCIE0);

    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);
}

ISR(USART_RX_vect)
{
    uint8_t d = UDR0;

    uint8_t next = (uint8_t)((rx_head + 1) & (RX_BUF_SIZE - 1));

    if (next == rx_tail) {
        rx_overflow = 1;
        return;
    }

    rx_buf[rx_head] = d;
    rx_head = next;
}

static int16_t rx_read(void)
{
    uint8_t d;

    if (rx_head == rx_tail) return -1;

    d = rx_buf[rx_tail];

    rx_tail = (uint8_t)((rx_tail + 1) & (RX_BUF_SIZE - 1));

    return d;
}

static void uart_putc(char c)
{
    while (!(UCSR0A & (1 << UDRE0)));

    UDR0 = c;
}

static void uart_puts_P(const char *p)
{
    char c;

    while ((c = (char)pgm_read_byte(p++)))
        uart_putc(c);
}

#define PUTS(s) uart_puts_P(PSTR(s))

static void uart_put_u32(uint32_t u)
{
    char buf[10];
    uint8_t i = 0;

    do {
        buf[i++] = (char)('0' + (u % 10));
        u /= 10;
    } while (u);

    while (i) uart_putc(buf[--i]);
}

static void uart_put_i32(int32_t v)
{
    if (v < 0) {

        uart_putc('-');

        uart_put_u32((uint32_t)(-(v + 1)) + 1UL);

    } else {

        uart_put_u32((uint32_t)v);
    }
}

static void timer1_inicio(void)
{
    TCCR1A = 0;

    TCCR1B = 0;

    TCNT1 = 0;

    TCCR1B = (1 << CS11);
}

static uint16_t timer1_fin(void)
{
    TCCR1B = 0;

    return TCNT1;
}

static char linea[MAX_LEN + 1];
static uint8_t linea_len;
static uint8_t linea_mala;
static uint8_t ultimo_cr;

static void mostrar_ayuda(void)
{
    PUTS("Solucionador de expresiones (enteros de 32 bits)\r\n");
    PUTS("  Operadores: + - * /  y parentesis ( )\r\n");
    PUTS("  Division entera. Maximo 80 caracteres por expresion.\r\n");
    PUTS("  Comandos: help, clear\r\n");
}

static void resolver(const char *expr)
{
    int32_t res = 0;
    uint8_t e;
    uint16_t ticks;

    timer1_inicio();

    e = calcular(expr, &res);

    ticks = timer1_fin();

    if (e == E_OK) {

        PUTS("= ");

        uart_put_i32(res);

        PUTS("\r\n[t = ");

        uart_put_u32(ticks >> 1);

        if (ticks & 1) PUTS(".5");

        PUTS(" us]\r\n");

        return;
    }

    PUTS("ERROR: ");

    switch (e) {

        case E_CHAR:
            PUTS("caracter invalido\r\n");
            break;

        case E_PAREN:
            PUTS("parentesis desbalanceados\r\n");
            break;

        case E_DIV0:
            PUTS("division por cero\r\n");
            break;

        case E_STACK:
            PUTS("desbordamiento de pila\r\n");
            break;

        case E_RANGE:
            PUTS("numero o resultado fuera de rango\r\n");
            break;

        default:
            PUTS("expresion invalida\r\n");
            break;
    }
}

static void fin_de_linea(void)
{
    if (linea_mala) {

        PUTS("ERROR: se perdieron datos (buffer de recepcion lleno)\r\n");

    } else if (linea_len > MAX_LEN) {

        PUTS("ERROR: expresion demasiado larga (maximo 80 caracteres)\r\n");

    } else {

        char *s = linea;
        char *fin = linea + linea_len;

        *fin = '\0';

        while (*s == ' ' || *s == '\t') s++;

        while (fin > s && (fin[-1] == ' ' || fin[-1] == '\t')) fin--;

        *fin = '\0';

        if (*s == '\0') {

        } else if (strcmp_P(s, PSTR("help")) == 0) {

            mostrar_ayuda();

        } else if (strcmp_P(s, PSTR("clear")) == 0) {

            PUTS("\x1b[2J\x1b[H");

        } else {

            resolver(s);
        }
    }

    linea_len = 0;
    linea_mala = 0;

    PUTS("> ");
}

static void procesar_byte(uint8_t c)
{
    if (c == '\r' || c == '\n') {

        if (c == '\n' && ultimo_cr) {
            ultimo_cr = 0;
            return;
        }

        ultimo_cr = (c == '\r');

#if ECO_LOCAL
        PUTS("\r\n");
#endif

        fin_de_linea();

        return;
    }

    ultimo_cr = 0;

    if (c == 0x08 || c == 0x7F) {

        if (linea_len > 0) {

            linea_len--;

#if ECO_LOCAL
            PUTS("\b \b");
#endif
        }

        return;
    }

    if (linea_len < MAX_LEN) linea[linea_len] = (char)c;

    if (linea_len < 255) linea_len++;

#if ECO_LOCAL
    if (c >= 0x20 && c < 0x7F) uart_putc((char)c);
#endif
}

int main(void)
{
    uart_init();

    sei();

    PUTS("\r\nUART listo. Escribe 'help'.\r\n> ");

    for (;;) {

        int16_t c;

        if (rx_overflow) {

            rx_overflow = 0;

            linea_mala = 1;
        }

        c = rx_read();

        if (c >= 0) procesar_byte((uint8_t)c);
    }
}
