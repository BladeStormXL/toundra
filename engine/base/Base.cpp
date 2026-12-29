#include "engine/base/Base.h"
#include "engine/base/FileCache.h"
#include "engine/base/Handle.h"
#include "engine/base/Prop.h"

void BaseDestroyContext() {
    HandleDestroy();
}

void BaseDestroyGlobal() {
    BaseFileDestroy();
    PropDestroy();
}

void BaseInitializeContext() {
    HandleInitialize();
}

void BaseInitializeGlobal() {
    PropInitialize();
    BaseFileInitialize();
}
