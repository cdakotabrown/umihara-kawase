/* Objects that stand in the map from the start: one placing routine per class. See docs/critters.md. */
#ifndef PLACEMENTS_H
#define PLACEMENTS_H
#include "game.h"

/* Called by the map loader through ObjectClass.place. False = this class cannot be placed. */
bool object_place(u16 class, bool left, u16 cell, u16 slot);
#endif
