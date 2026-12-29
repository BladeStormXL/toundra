#pragma once

// Functions the optimiser of the whole program would like to spoil for a hook, one for each way. Marked.cpp is compiled as the marked
// libraries of the client are (cmake/Hooks.cmake).

struct Vec {
    float x, y, z;
};

struct Shape {
    virtual ~Shape() = default;
    virtual int Sides(int a);
    int n = 3;
};

struct Square : Shape {
    int Sides(int a) override;
};

extern int g_state;
extern int g_sink;

int Small(int a);
int AlwaysSeven(int a, int always);
int Ignores(int a, int unused);
bool AlwaysTrue();
int OnlyReads(int a);
int TwinA(int a, int b);
int TwinB(int a, int b);
int Tail(int a);
int* GivesItsArgument(int* p);
int Special(int (*fn)(int), int n);
int Dropped(int a);
int CallsStatic(int a);
Vec ByValue(float a);
int Walk(int n);
int Increase(int a);
int Decrease(int a);
void Ends(int code);
