/*
 * puff (zlib contrib, the extractor's copy with the output length returned
 * through a pointer): a BOUNDED inflate for the files of a cart that is not
 * running. The game's own inflater (decompress.c) writes as far as a stream
 * tells it to, which is fine for the cart the loader vetted and not for 240
 * mods read one after the other (romdata.c romdataPuff, modmissions.c).
 *
 * Built here, under port/src, so the soft reset's range table counts its
 * statics as port state (scripts/port/gen_softreset_ranges.py classifies by
 * source folder).
 */
#include "../../tools/extractor/puff.c"
