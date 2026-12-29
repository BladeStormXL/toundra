#include "game/data/TableReading.h"

template <>
void TableReaders::Give<7>(std::span<Reader> readers) {
    GivePart<7>(readers, HeldRows());
}
