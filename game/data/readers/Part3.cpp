#include "game/data/TableReading.h"

template <>
void TableReaders::Give<3>(std::span<Reader> readers) {
    GivePart<3>(readers, HeldRows());
}
