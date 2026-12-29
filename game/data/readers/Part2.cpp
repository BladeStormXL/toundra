#include "game/data/TableReading.h"

template <>
void TableReaders::Give<2>(std::span<Reader> readers) {
    GivePart<2>(readers, HeldRows());
}
