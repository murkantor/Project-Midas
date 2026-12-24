/**
 * cartcode.c - the loaded cart's code words by N64 address, for the constants the
 * port reads out of the game's own code (cartconst.c and others).
 */
#include <ultra64.h>
#include "port_util.h"
#include "cartcode.h"
#include "romdata.h"

#define CC_BOOT_LO   0x1000u
#define CC_BOOT_HI   0x21990u
#define CC_GAME_LO   0x34B30u
#define CC_GAME_HI   0x117880u
#define CC_GAME_VA   0x7F000000u
#define CC_BOOT_VA   0x70000400u

/** The word at a boot or game code address; 0 = not code, or no cart. */
u32 portCartCodeCartWord(u32 vaddr)
{
    u32 size = 0, o;
    const u8 *rom = romdataRom(&size);

    vaddr &= ~3u;
    if (vaddr >= 0x80000400u && vaddr < 0x80000400u + (CC_BOOT_HI - CC_BOOT_LO)) {
        vaddr -= 0x10000000u;
    }
    if (vaddr >= CC_GAME_VA && vaddr < CC_GAME_VA + (CC_GAME_HI - CC_GAME_LO)) {
        o = CC_GAME_LO + (vaddr - CC_GAME_VA);
    } else if (vaddr >= CC_BOOT_VA && vaddr < CC_BOOT_VA + (CC_BOOT_HI - CC_BOOT_LO)) {
        o = CC_BOOT_LO + (vaddr - CC_BOOT_VA);
    } else {
        return 0;
    }
    return rom != NULL && o + 4 <= size ? portBe32(rom + o) : 0;
}

/** Only the retail cart loads: its words are the stock ones. */
u32 portCartCodeStockWord(u32 vaddr)
{
    return portCartCodeCartWord(vaddr);
}

s32 portCartCodeWordsChanged(u32 vaddr, u32 len)
{
    (void) vaddr;
    (void) len;
    return 0;
}
