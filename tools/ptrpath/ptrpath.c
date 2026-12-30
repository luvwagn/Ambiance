/*
 * ptrpath - moves the mouse pointer along a straight line on the front
 * screen, the same way every time, so what a program does as the pointer
 * passes over it can be timed (Ambiance's hover, with its Debug log on).
 *
 *   ptrpath FROM=<x>,<y> TO=<x>,<y> [STEPS=<n>] [DELAY=<ms>] [REPEAT=<n>] [BACK] [WAIT=<s>] [CLICK]
 *
 * Each step puts the pointer at the next point of the line through
 * input.device (IECLASS_NEWPOINTERPOS, in the front screen's pixels), so
 * the system's mouse speed and acceleration play no part. STEPS points
 * (default 40), DELAY ms apart (default 50); REPEAT runs (default 1); BACK
 * comes back along the line after each run; WAIT seconds first (to bring
 * the program's screen to the front); CLICK clicks the left button at each
 * point (press and release) after moving there. CTRL-C stops it. It prints the
 * front screen's size, and how long the runs took.
 * Copyright (c) 2026 Brian King, MIT
 */
#include <exec/types.h>
#include <exec/memory.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <devices/timer.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <intuition/screens.h>
#include <dos/dos.h>
#include <dos/rdargs.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/timer.h>
#include <stdio.h>

static const char __attribute__((used)) version[] = "$VER: ptrpath 1.1 (30.12.2026)";

extern struct ExecBase *SysBase;
struct IntuitionBase *IntuitionBase;
struct Device *TimerBase;

static BOOL two(const char *s, LONG *a, LONG *b)
{
    LONG n;
    if (!s || (n = StrToLong((CONST_STRPTR)s, a)) <= 0 || s[n] != ',')
        return FALSE;
    return StrToLong((CONST_STRPTR)s + n + 1, b) > 0;
}

int main(void)
{
    static const char tmpl[] = "FROM/K/A,TO/K/A,STEPS/K/N,DELAY/K/N,REPEAT/K/N,BACK/S,WAIT/K/N,CLICK/S";
    LONG args[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    struct RDArgs *ra;
    struct MsgPort *ip = NULL, *tp = NULL;
    struct IOStdReq *ir = NULL;
    struct timerequest *tr = NULL;
    struct InputEvent ev;
    struct IEPointerPixel pp;
    struct Screen *scr;
    struct EClockVal e0, e1;
    ULONG efreq;
    LONG x0, y0, x1, y1, steps = 40, delay = 50, repeat = 1, wait = 0, r, k, moves = 0;
    BOOL back, click, brk = FALSE;
    int rc = 20;
    char line[160];

    if (!(ra = ReadArgs((CONST_STRPTR)tmpl, args, NULL))) {
        PutStr((CONST_STRPTR)"ptrpath FROM=<x>,<y> TO=<x>,<y> [STEPS=<n>] [DELAY=<ms>] [REPEAT=<n>] [BACK] [WAIT=<s>] [CLICK]\n");
        return 20;
    }
    if (!two((const char *)args[0], &x0, &y0) || !two((const char *)args[1], &x1, &y1)) {
        PutStr((CONST_STRPTR)"ptrpath: FROM and TO are <x>,<y>\n");
        FreeArgs(ra);
        return 20;
    }
    if (args[2])
        steps = *(LONG *)args[2];
    if (args[3])
        delay = *(LONG *)args[3];
    if (args[4])
        repeat = *(LONG *)args[4];
    back = args[5] != 0;
    click = args[7] != 0;
    if (args[6])
        wait = *(LONG *)args[6];
    if (steps < 1)
        steps = 1;
    if (delay < 0)
        delay = 0;
    if (repeat < 1)
        repeat = 1;

    IntuitionBase = (struct IntuitionBase *)OpenLibrary((CONST_STRPTR)"intuition.library", 36);
    if (!IntuitionBase)
        goto out;
    if (!(ip = CreateMsgPort()) || !(tp = CreateMsgPort()))
        goto out;
    if (!(ir = (struct IOStdReq *)CreateIORequest(ip, sizeof(*ir))) ||
        !(tr = (struct timerequest *)CreateIORequest(tp, sizeof(*tr))))
        goto out;
    if (OpenDevice((CONST_STRPTR)"input.device", 0, (struct IORequest *)ir, 0)) {
        ir->io_Device = NULL;
        PutStr((CONST_STRPTR)"ptrpath: input.device did not open\n");
        goto out;
    }
    if (OpenDevice((CONST_STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)tr, 0)) {
        tr->tr_node.io_Device = NULL;
        goto out;
    }
    TimerBase = tr->tr_node.io_Device;
    efreq = ReadEClock(&e0);

    if (wait > 0)
        Delay(wait * 50);
    scr = IntuitionBase->FirstScreen;
    sprintf(line, "ptrpath: front screen %ldx%ld \"%.40s\"; %ld,%ld to %ld,%ld, %ld steps %ld ms apart, %ld run%s%s\n",
            (long)scr->Width, (long)scr->Height, scr->Title ? (const char *)scr->Title : "", (long)x0, (long)y0,
            (long)x1, (long)y1, (long)steps, (long)delay, (long)repeat, repeat == 1 ? "" : "s",
            back ? ", there and back" : "");
    PutStr((CONST_STRPTR)line);

    ReadEClock(&e0);
    for (r = 0; r < repeat && !brk; r++) {
        int leg;
        for (leg = 0; leg < (back ? 2 : 1) && !brk; leg++)
            for (k = 0; k <= steps && !brk; k++) {
                LONG j = leg ? steps - k : k;
                if (SetSignal(0, SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C) {
                    brk = TRUE;
                    break;
                }
                pp.iepp_Screen = IntuitionBase->FirstScreen;
                pp.iepp_Position.X = (WORD)(x0 + (x1 - x0) * j / steps);
                pp.iepp_Position.Y = (WORD)(y0 + (y1 - y0) * j / steps);
                ev.ie_NextEvent = NULL;
                ev.ie_Class = IECLASS_NEWPOINTERPOS;
                ev.ie_SubClass = IESUBCLASS_PIXEL;
                ev.ie_Code = IECODE_NOBUTTON;
                ev.ie_Qualifier = 0;
                ev.ie_EventAddress = (APTR)&pp;
                ir->io_Command = IND_WRITEEVENT;
                ir->io_Data = (APTR)&ev;
                ir->io_Length = sizeof(ev);
                DoIO((struct IORequest *)ir);
                moves++;
                if (click) {
                    int b;
                    for (b = 0; b < 2; b++) {
                        ev.ie_NextEvent = NULL;
                        ev.ie_Class = IECLASS_RAWMOUSE;
                        ev.ie_SubClass = 0;
                        ev.ie_Code = b ? (IECODE_LBUTTON | IECODE_UP_PREFIX) : IECODE_LBUTTON;
                        ev.ie_Qualifier = IEQUALIFIER_RELATIVEMOUSE | (b ? 0 : IEQUALIFIER_LEFTBUTTON);
                        ev.ie_X = ev.ie_Y = 0;
                        ir->io_Command = IND_WRITEEVENT;
                        ir->io_Data = (APTR)&ev;
                        ir->io_Length = sizeof(ev);
                        DoIO((struct IORequest *)ir);
                    }
                }
                if (delay) {
                    tr->tr_node.io_Command = TR_ADDREQUEST;
                    tr->tr_time.tv_secs = (ULONG)delay / 1000;
                    tr->tr_time.tv_micro = (ULONG)delay % 1000 * 1000;
                    DoIO((struct IORequest *)tr);
                }
            }
    }
    ReadEClock(&e1);
    {
        unsigned long long t = (((unsigned long long)e1.ev_hi << 32) | e1.ev_lo) -
                               (((unsigned long long)e0.ev_hi << 32) | e0.ev_lo);
        sprintf(line, "ptrpath: %ld moves in %lu ms%s\n", (long)moves, (unsigned long)(t * 1000ULL / efreq),
                brk ? " (stopped, CTRL-C)" : "");
        PutStr((CONST_STRPTR)line);
    }
    rc = brk ? 5 : 0;
out:
    if (tr) {
        if (tr->tr_node.io_Device)
            CloseDevice((struct IORequest *)tr);
        DeleteIORequest((struct IORequest *)tr);
    }
    if (ir) {
        if (ir->io_Device)
            CloseDevice((struct IORequest *)ir);
        DeleteIORequest((struct IORequest *)ir);
    }
    if (tp)
        DeleteMsgPort(tp);
    if (ip)
        DeleteMsgPort(ip);
    if (IntuitionBase)
        CloseLibrary((struct Library *)IntuitionBase);
    FreeArgs(ra);
    return rc;
}
