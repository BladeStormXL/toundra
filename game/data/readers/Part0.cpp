#include "game/data/TableReading.h"

template <>
void TableReaders::Give<0>(std::span<Reader> readers) {
    GivePart<0>(readers, HeldRows());
}
