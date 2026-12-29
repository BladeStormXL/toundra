#include "game/data/TableReading.h"

template <>
void TableReaders::Give<5>(std::span<Reader> readers) {
    GivePart<5>(readers, HeldRows());
}
