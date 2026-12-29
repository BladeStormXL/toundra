#include "game/data/TableReading.h"

template <>
void TableReaders::Give<4>(std::span<Reader> readers) {
    GivePart<4>(readers, HeldRows());
}
