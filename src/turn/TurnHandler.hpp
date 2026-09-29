#ifndef TURNHANDLER_H
#define TURNHANDLER_H

void runGame(Dungeon& d);

// b516 (owner round-41): expose the transient fleet-step promise (a slipped blow in the
// skirmisher's greaves / a landed shot on the harrier's recurve buy the next step a x1.5 pace)
// so the sidebar can light it up "when applicable". Read-only; internal detail is g_fleetStep.
bool playerHasFleetStep();

// b792 (owner round-76): "butcher's gloves either don't activate hamper buff for retiarius's
// net stun or doesn't show it in right sidebar". They DID activate (monsterHindered reads
// nettedTurns) -- what never existed was any tell. True while the gloves are worn and a live
// hindered foe stands in melee reach, i.e. exactly when the rider will bite on the next blow.
bool butcherCleaverLive(const Dungeon& d);

#endif