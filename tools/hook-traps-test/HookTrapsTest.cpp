// HookTrapsTest: a hook on each function of Marked.cpp must meet every call, get the arguments of the caller and give it its result,
// whatever the optimiser knows. Two programs: the callers in another file than the functions, and in the same one, where it sees most.
// To run again with each new compiler: it holds what cmake/Hooks.cmake asks of it to be true.
//
//   cmake --build <dir> --target HookTrapsTest HookTrapsTestOneFile
//
// Exit code: 0 every trap is closed, 1 a hook was not met.
#include <cstdio>
#include "Hooks.h"
#include "Marked.h"

static int CallsTwice(int a) {
    return OnlyReads(a) + OnlyReads(a);
}

int main(int argc, char**) {
    HooksPut();
    Check("a function small enough to be copied into its caller", Small(argc) == argc * 3 + 1 + 1000);
    Check("a constant all its callers give, pushed into it", AlwaysSeven(argc, 7) + AlwaysSeven(argc + 1, 7) == 200);
    Ignores(argc, 41);
    Ignores(argc, 41);
    Check("an argument it does not read, not given any more", Seen(3) == 82);
    Check("a result known in advance", !AlwaysTrue());
    g_state = argc + 9;
    OnlyReads(argc);
    Check("a function that writes nothing: what the hook writes is read again", g_state == 77);
    int before = Seen(5);
    g_sink = CallsTwice(argc) & 0;
    Check("two equal calls made one", Seen(5) - before == 2);
    const int a = TwinA(argc + 6, 4);
    Check("two equal functions made one", a == 1 && TwinB(argc + 6, 4) != 1);
    before = Seen(5);
    Tail(argc);
    Check("a call at the end of a function, made a jump", Seen(8) == 1 && Seen(5) == before + 1);
    Square square;
    Shape* const shape = &square;
    Check("a virtual call whose class is known", shape->Sides(argc) == 500);
    int v = argc;
    Check("a result known to be the argument", *GivesItsArgument(&v) == 4242);
    const int sum = Special(&Increase, 3) + Special(&Decrease, 3) + Special(&Increase, 3);
    Check("a copy of the function made for one argument", Seen(11) == 3 && sum == 3);
    Dropped(argc);
    Check("a result nobody reads: next gives it all the same", Seen(12) == argc * 2);
    const int both = CallsStatic(argc);
    Check("a static function, its pointers turned into values", Seen(13) == 2 * (argc * 100 + 2) && both == 2000);
    const Vec at = ByValue(static_cast<float>(argc));
    Check("a structure and floats given back by value", at.x == argc && at.y == 99.0f && at.z == argc + 2);
    Walk(argc + 4);
    Check("a function that ends by calling itself, made a loop", Seen(15) == argc + 5);
    Ends(3);
    Check("a function that never returns: its hook does", true);
    return Missed() ? 1 : 0;
}
