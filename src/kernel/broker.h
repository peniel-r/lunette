// The side of an isolated app that may do something. It trusts nothing that comes from the app, and checks by itself
// what app.toml allows.
#ifndef LUNETTE_BROKER_H
#define LUNETTE_BROKER_H

#include "kernel/wire.h"

// Works for the app until its side of the wire is closed. `app` is one of its own, with the same package
void broker_serve(App *app, const Wire *wire, const WireTable *table);

#endif
