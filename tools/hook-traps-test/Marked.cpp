#include "Marked.h"
#include <cstdio>
#include <cstdlib>

int g_state = 5;
int g_sink = 0;

int Shape::Sides(int a) {
    return a + this->n;
}

int Square::Sides(int a) {
    return a + 4;
}

int Small(int a) {
    return a * 3 + 1;
}

int AlwaysSeven(int a, int always) {
    g_sink += a;
    return always;
}

int Ignores(int a, int) {
    g_sink ^= a;
    return a + 1;
}

bool AlwaysTrue() {
    g_sink++;
    return true;
}

int OnlyReads(int a) {
    int sum = 0;

    for (int i = 0; i < a; i++) {
        sum += g_sink * i;
    }

    return sum;
}

int TwinA(int a, int b) {
    return (a * b) ^ (a + b) ^ g_sink;
}

int TwinB(int a, int b) {
    return (a * b) ^ (a + b) ^ g_sink;
}

int Tail(int a) {
    return OnlyReads(a + 1);
}

int* GivesItsArgument(int* p) {
    *p += 1;
    return p;
}

int Increase(int a) {
    return a + 1;
}

int Decrease(int a) {
    return a - 1;
}

int Special(int (*fn)(int), int n) {
    int sum = 0;

    for (int i = 0; i < n; i++) {
        sum += fn(i) ^ g_sink;
        sum = sum * 7 + fn(sum);
        g_sink += sum & 1;
    }

    return sum;
}

int Dropped(int a) {
    g_sink += a;
    return a * 2;
}

static int LoadsBoth(const Vec* v, const int* k) {
    return static_cast<int>(v->x + v->z) + *k;
}

int CallsStatic(int a) {
    const Vec v{ static_cast<float>(a), 1.0f, 2.0f };
    const int k = a;
    return LoadsBoth(&v, &k) + LoadsBoth(&v, &a);
}

Vec ByValue(float a) {
    return { a, a + 1.0f, a + 2.0f };
}

int Walk(int n) {
    g_sink += n;

    if (n <= 0) {
        return g_sink;
    }

    return Walk(n - 1);
}

void Ends(int code) {
    fflush(stdout);
    exit(code);
}
