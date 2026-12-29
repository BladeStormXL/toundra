#include "game/data/TableReading.h"

template <>
void TableReaders::Give<6>(std::span<Reader> readers) {
    GivePart<6>(readers, HeldRows());
}
