/*
 * SWOP'N'POP (docs/port/swopnpop.md; Murk 2026-11-21: "Swop'n'Pop from Wreck's
 * tourny edition"). A deathmatch in which, every 10-25 seconds, the players
 * rotate into each other's BODIES: position, view, character, health, armor
 * and guns go with the body; the screen, the controls, the name and the score
 * stay with the player.
 *
 * As the Tournament Edition cart does it (its setup AI list 0x1004, the same in
 * all 106 setups; the cheat "Swop 'N' Pop" only arms it):
 *   - the wait is drawn from a random byte: < 0x4D 15 s, < 0x9A 20 s, < 0xE8
 *     25 s, else 10 s;
 *   - a swap rotates g_playerPointers[] by one - slot i takes the body slot
 *     i - 1 had - and the perspective height with it; the control style is
 *     written back so it stays with the human;
 *   - no message, no sound, no change to the scoring.
 * The port's differences: only players with their watch closed (and, online,
 * whose seat is held) take part in a swap - the cart rotated an open menu into
 * another player's hands; fewer than two such players skip that swap. A dead or
 * dying body DOES take part, as on the cart (2026-12-18; until then it sat out). The character index (player_char[]) moves with the
 * body, so the eye height and the scoreboard follow the model.
 *
 * WHO HOLDS WHICH BODY is one word: body[i] = the stage-load slot whose body
 * slot i holds now (identity at the load). Offline and on a host this file
 * decides it (portSwopTick, once a frame before the passes); online it rides
 * the snapshot's game block (proto 93, netgamestate.swop) and every other
 * machine - a client, a spectator, a replay - permutes its own pointers to
 * match BEFORE the snapshot's player states are applied (portSwopApply), so
 * seat i's state always lands on the same body the host captured it from. The
 * manifest carries the word at the stage load (kept current on the host with
 * the characters), which a late joiner adopts as labels: its bodies are built
 * in today's seats already.
 */
#include <ultra64.h>
#include <bondconstants.h>
#include <bondtypes.h>
#include <bondgame.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bondview.h"
#include "player.h"
#include "front.h"
#include "lv.h"
#include "port_game.h"

#define SWOP_SLOTS 8

extern s32 g_gameOverFlag;
extern s32 player_char[];
extern s32 portMpHeadP1(s32 player);                  /* front.c */
extern void portMpHeadP1Set(s32 player, s32 headp1);

static u8 s_Body[SWOP_SLOTS];   /* the stage-load slot whose body each slot holds */
static s32 s_Next;              /* mission time (60 Hz) of the next swap, 0 = not drawn yet */
static u32 s_Rand;

s32 portSwopActive(void)
{
    return get_scenario() == SCENARIO_SWOPNPOP && portRegimeCount() >= 2;
}

/** the bodies as the wire's word: 3 bits a slot, (body - slot) & 7 - the
 * identity is 0, as the zeroed common base and a match without swaps read */
u32 portSwopWord(void)
{
    u32 w = 0;
    s32 i;

    if (!portSwopActive())
    {
        return 0;
    }
    for (i = 0; i < SWOP_SLOTS; i++)
    {
        w |= (u32) ((s_Body[i] - i) & 7) << (3 * i);
    }
    return w;
}

/** a word back to bodies; FALSE when it is no permutation (a corrupt word) */
static s32 swopDecode(u32 w, u8 body[SWOP_SLOTS])
{
    u32 seen = 0;
    s32 i;

    for (i = 0; i < SWOP_SLOTS; i++)
    {
        body[i] = (u8) ((i + ((w >> (3 * i)) & 7u)) & 7);
        seen |= 1u << body[i];
    }
    return seen == 0xFFu;
}

/** slots a and b trade bodies */
static void swopSlots(s32 a, s32 b)
{
    struct player *pa = g_playerPointers[a];
    struct player *pb = g_playerPointers[b];
    u8 t8;
    f32 tf;
    s32 ts;

    t8 = s_Body[a];
    s_Body[a] = s_Body[b];
    s_Body[b] = t8;
    if (pa == NULL || pb == NULL)
    {
        return;   /* (a slot the stage did not load: the label alone moves) */
    }
    g_playerPointers[a] = pb;
    g_playerPointers[b] = pa;
    /* with the body: the character's eye height and the character itself */
    tf = g_playerPlayerData[a].player_perspective_height;
    g_playerPlayerData[a].player_perspective_height = g_playerPlayerData[b].player_perspective_height;
    g_playerPlayerData[b].player_perspective_height = tf;
    {   /* a head of the player's own moves with its character (front.c) */
        const s32 ha = portMpHeadP1(a);
        const s32 hb = portMpHeadP1(b);

        ts = player_char[a];
        player_char[a] = player_char[b];
        player_char[b] = ts;
        portMpHeadP1Set(a, hb);
        portMpHeadP1Set(b, ha);
    }
    /* with the human: the control style (the cart writes it back too) */
#define SWOP_KEEP(field, tmp) tmp = pa->field; pa->field = pb->field; pb->field = tmp
    {
        s32 i0, i1;
        f32 f2;
        s32 i3;
        u32 u4;

        SWOP_KEEP(cur_player_control_type_0, i0);
        SWOP_KEEP(cur_player_control_type_1, i1);
        SWOP_KEEP(cur_player_control_type_2, f2);
        SWOP_KEEP(neg_vspacing_for_control_type_entry, i3);
        SWOP_KEEP(has_set_control_type_data, u4);
    }
#undef SWOP_KEEP
}

/** g_CurrentPlayer / g_playerPerm follow the pointers that moved under them */
static void swopRefreshCurrent(void)
{
    set_cur_player(get_cur_playernum());
}

static void swopLog(const char *why)
{
    fprintf(stderr, "ge: swop: %s t=%d bodies %d%d%d%d%d%d%d%d\n", why, (int) getMissiontimer(),
            s_Body[0], s_Body[1], s_Body[2], s_Body[3], s_Body[4], s_Body[5], s_Body[6], s_Body[7]);
}


/** the stage is loaded (boss.c, beside netStageLoaded): every slot holds its
 * own body; a machine that loaded from a manifest takes that manifest's word
 * as labels (a late joiner: its bodies are built in today's seats) */
void portSwopStageStart(void)
{
    s32 i;

    for (i = 0; i < SWOP_SLOTS; i++)
    {
        s_Body[i] = (u8) i;
    }
    s_Next = 0;
    s_Rand = (u32) osGetCount() * 2654435761u + 0x53574F50u;
}

/** the cart's wait: a random byte picks 15 / 20 / 25 / 10 seconds */
static s32 swopWait(void)
{
    static s32 fixed = -2;   /* GE_SWOPSECS=n (harness): every wait n seconds */
    u32 r;

    if (fixed == -2)
    {
        const char *e = getenv("GE_SWOPSECS");

        fixed = (e != NULL && atoi(e) > 0) ? atoi(e) : -1;
    }
    if (fixed > 0)
    {
        return fixed * 60;
    }
    s_Rand = s_Rand * 1664525u + 1013904223u;
    r = (s_Rand >> 16) & 0xFFu;
    return ((r < 0x4Du) ? 15 : (r < 0x9Au) ? 20 : (r < 0xE8u) ? 25 : 10) * 60;
}

/** may slot i take part in a swap now? */
static s32 swopEligible(s32 i)
{
    const struct player *p = g_playerPointers[i];

    if (p == NULL || p->prop == NULL || p->mpmenuon)
    {
        return FALSE;   /* the watch is up */
    }
    /* a dead or dying body takes part, as on the cart (Murk 2026-12-18: "should swap into dead /
     * dying players not just alive ones"): the death and the respawn go with the body */
    return TRUE;
}

/** offline and the host, once a frame before the passes (lv.c): the timer, and
 * at its end the rotation - each taking player gets the body of the one before */
void portSwopTick(void)
{
    s32 list[SWOP_SLOTS];
    s32 n = 0, i, now;

    if (!portSwopActive() || g_gameOverFlag)
    {
        return;
    }
    now = getMissiontimer();
    if (s_Next == 0)
    {
        s_Next = now + swopWait();
        return;
    }
    if (now < s_Next)
    {
        return;
    }
    s_Next = now + swopWait();
    for (i = 0; i < getPlayerCount() && i < SWOP_SLOTS; i++)
    {
        if (swopEligible(i))
        {
            list[n++] = i;
        }
    }
    if (n < 2)
    {
        fprintf(stderr, "ge: swop: skipped t=%d (%d player(s) could swap)\n", now, n);
        return;
    }
    for (i = n - 1; i > 0; i--)
    {
        swopSlots(list[i], list[i - 1]);   /* ...so list[i] ends with the body list[i - 1] had */
    }
    swopRefreshCurrent();
    swopLog("swap");
}

/** a client / a spectator / a replay, a snapshot is about to be applied
 * (netpredict.c): this machine's bodies to the host's word, first */
void portSwopApply(u32 word)
{
    u8 body[SWOP_SLOTS];
    s32 i, j, moved = 0;

    if (!portSwopActive() || !swopDecode(word, body))
    {
        return;
    }
    for (i = 0; i < SWOP_SLOTS; i++)
    {
        if (s_Body[i] == body[i])
        {
            continue;
        }
        for (j = i + 1; j < SWOP_SLOTS && s_Body[j] != body[i]; j++)
        {
        }
        if (j < SWOP_SLOTS)
        {
            swopSlots(i, j);
            moved = 1;
        }
    }
    if (moved)
    {
        swopRefreshCurrent();
        swopLog("applied");
    }
}
