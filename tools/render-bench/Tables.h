#pragma once

#include <vector>
#include "engine/formats/tables/TableFiles.h"
#include "tools/format-check/FillTable.h"

/** The files of a table the open archives hold, whole: the 3.3.5 one, then the newer ones in the order they are read. */
std::vector<TableReport::File> ReadFilesOf(const Formats::TableFiles& names);

/**
 * What the client holds of the tables it reads as rows, once it has read its archives: for each one the files it was
 * made of, the rows each gave, and a walk over every row and text.
 * The text is printed; the files themselves, as the archives gave them, are written under the folder, for a check that
 * reads them again outside the client.
 *
 * @param folder    where the files are written, with the folders of their names; empty to write none
 * @return          false when a file was refused, a text is not UTF-8, a row is not found by its id or a file cannot be written
 */
bool TablesReport(const char* folder);
