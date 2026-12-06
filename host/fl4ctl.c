/* fl4ctl -- minimal camera-side helper for the A7R3A FL4 kernel module.
 *
 * The module hooks sys_write() and treats write(fd, buf, count) with fd in
 * 0x7E57..0x7E5E as its control channel.  Nothing on the camera speaks that
 * channel except the menu .so, so this tiny freestanding binary lets a host
 * script drive it: select a look, set the pipeline mask, or make the module
 * printk its STAT counters (which land in dmesg).
 *
 *   fl4ctl stat             -> STAT  (gen/sel/mask/cat/en/app/byp + calls/hits)
 *   fl4ctl sel N            -> pick look N (needs a loaded catalog, see cat=)
 *   fl4ctl mask N           -> pipeline mask (1 mtx | 2 coef | 4 gamma | 8 grid)
 *   fl4ctl apply SEL PACKED -> APPLY (SEL + packed adjust word)
 *
 * Prints exactly one line:  fl4ctl: <cmd> rc=<signed decimal>
 * Exit code 0 when rc == 0, otherwise 1.
 *
 * build: arm-none-eabi-gcc -O2 -march=armv7-a -marm -mfloat-abi=soft
 *        -fno-builtin -nostdlib -static -no-pie -fno-pic
 *        -Wl,-e,_start -Wl,--build-id=none -o fl4ctl fl4ctl.c
 */

#define FD_SEL   0x7E57u
#define FD_MASK  0x7E58u
#define FD_STAT  0x7E59u
#define FD_APPLY 0x7E5Du

#define SYS_WRITE 4
#define SYS_EXIT  1

static long sys3(long nr, long a, long b, long c)
{
    register long r0 __asm__("r0") = a;
    register long r1 __asm__("r1") = b;
    register long r2 __asm__("r2") = c;
    register long r7 __asm__("r7") = nr;
    __asm__ volatile("svc 0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7)
                     : "memory", "cc");
    return r0;
}

static unsigned slen(const char *s)
{
    unsigned n = 0;
    while (s[n])
        n++;
    return n;
}

static void out(const char *s)
{
    sys3(SYS_WRITE, 1, (long)s, (long)slen(s));
}

/* signed decimal with no libc: /10 and %10 are constant divides, so gcc
 * strength-reduces them instead of calling __aeabi_idiv. */
static void out_int(long v)
{
    char buf[16];
    unsigned u;
    int i = 15;
    int neg = 0;

    buf[i] = 0;
    if (v < 0) {
        neg = 1;
        u = (unsigned)(-(v + 1)) + 1u;
    } else {
        u = (unsigned)v;
    }
    do {
        buf[--i] = (char)('0' + (int)(u % 10u));
        u /= 10u;
    } while (u);
    if (neg)
        buf[--i] = '-';
    out(&buf[i]);
}

static int parse_num(const char *s, unsigned *dst)
{
    unsigned v = 0;
    int any = 0;

    if (!s || !*s)
        return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        for (; *s; s++) {
            unsigned d;
            if (*s >= '0' && *s <= '9') d = (unsigned)(*s - '0');
            else if (*s >= 'a' && *s <= 'f') d = (unsigned)(*s - 'a' + 10);
            else if (*s >= 'A' && *s <= 'F') d = (unsigned)(*s - 'A' + 10);
            else return 0;
            v = (v << 4) | d;
            any = 1;
        }
    } else {
        for (; *s; s++) {
            if (*s < '0' || *s > '9')
                return 0;
            v = v * 10u + (unsigned)(*s - '0');
            any = 1;
        }
    }
    if (!any)
        return 0;
    *dst = v;
    return 1;
}

/* argc/argv are read straight off the initial stack. */
int fl4_main(long argc, char **argv)
{
    long rc;
    unsigned a = 0, b = 0;

    out("fl4ctl: ");
    if (argc < 2) {
        out("usage\n");
        return -1;
    }
    out(argv[1]);
    out(" ");

    if (argv[1][0] == 's' && argv[1][1] == 't') {          /* stat */
        rc = sys3(SYS_WRITE, (long)FD_STAT, 0, 0);
    } else if (argv[1][0] == 's' && argv[1][1] == 'e') {   /* sel */
        if (argc < 3 || !parse_num(argv[2], &a))
            rc = -22;
        else
            rc = sys3(SYS_WRITE, (long)FD_SEL, 0, (long)a);
    } else if (argv[1][0] == 'm') {                        /* mask */
        if (argc < 3 || !parse_num(argv[2], &a))
            rc = -22;
        else
            rc = sys3(SYS_WRITE, (long)FD_MASK, 0, (long)a);
    } else if (argv[1][0] == 'a') {                        /* apply */
        if (argc < 4 || !parse_num(argv[2], &a) || !parse_num(argv[3], &b))
            rc = -22;
        else
            rc = sys3(SYS_WRITE, (long)FD_APPLY, (long)b, (long)a);
    } else {
        out("unknown\n");
        return -1;
    }
    out("rc=");
    out_int(rc);
    out("\n");
    return (rc == 0) ? 0 : 1;
}

__attribute__((naked, noreturn)) void _start(void)
{
    __asm__ volatile(
        "ldr r0, [sp]      \n"   /* argc          */
        "add r1, sp, #4    \n"   /* argv          */
        "bl  fl4_main      \n"
        "mov r7, #1        \n"   /* SYS_exit      */
        "svc #0            \n");
}
