#include <ultra64.h>
#include <bondgame.h>
#include "chrobjdata.h"

//D:8003D410
#include <assets/obseg/chr/chrModelFileHeaders.inc.c>

//D:8003DE10  (81 x 20 B, found by walking the ROM's cdata: first record -> the first chr header 8003D410, "CcamguardZ"; ends at chrHeadHats 8003E464)
//struct ChrModelFileRecord c_item_entries[] = {
#include <assets/obseg/chr/chrModelFileRecords.inc.c>

//D:8003E464
#include <assets/obseg/chr/chrHeadHats.inc.c>
