#include "game/data/TableReading.h"

template <>
void TableReaders::Give<1>(std::span<Reader> readers) {
    GivePart<1>(readers, HeldRows());
}
