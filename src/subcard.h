/*
 * Ambiance - a DVD's subpictures for the ZZ9000's own layer (subcard.c):
 * whole subpicture units, as the disc has them, taken from the packs given
 * to the card, with their streams' raw 33-bit times
 * Copyright (c) 2026 Brian King, MIT licence
 *
 * The card draws them itself (firmware pull request 360). Unlike spu.c,
 * nothing is decoded here: a unit goes to the card as its bytes. The
 * film's own picture times are followed too, so that a unit read after the
 * disc's times start afresh (a new cell, a menu looping) waits for the card
 * to say its pictures have got there (DECODE's PTS_JUMP): the card times
 * everything by the stream's PTS and would take such a unit as due at once.
 */
#ifndef AMB_SUBCARD_H
#define AMB_SUBCARD_H

#include <exec/types.h>

typedef unsigned long long ScPts;          /* 90 kHz, 33 bits */

#define SC_QUEUE 8                          /* units held for the card */

struct ScUnit {
    UBYTE *data;
    ULONG len;
    ScPts pts;
    BOOL has_pts;
    ULONG seg;                              /* the run of times it belongs to */
};

struct SubCard;

struct SubCard *sc_new(void);
void sc_free(struct SubCard *sc);
/* The subpicture stream followed (0-31; -1: none). Another: what was being
 * gathered and what is queued dropped, and sc_changed says so once. */
void sc_stream(struct SubCard *sc, LONG stream);
BOOL sc_changed(struct SubCard *sc);
/* Whole 2048-byte packs (n bytes) as they go to the card: read where it
 * matters only (the card's memory, across the bus). */
void sc_tap(struct SubCard *sc, const volatile UBYTE *packs, ULONG n);
/* The oldest unit gathered (NULL: none), and let go. */
const struct ScUnit *sc_peek(struct SubCard *sc);
void sc_pop(struct SubCard *sc);
/* The run of times the packs tapped last are in (0 at first, one more each
 * time the film's times jump by more than a second), and the first picture
 * time of the last sc_tap (FALSE: none in it). */
ULONG sc_segment(struct SubCard *sc);
BOOL sc_chunk_pts(struct SubCard *sc, ScPts *pts);
/* For the log: units gathered, dropped (the queue full), not units. */
void sc_counts(struct SubCard *sc, ULONG *units, ULONG *dropped, ULONG *bad);

#endif
