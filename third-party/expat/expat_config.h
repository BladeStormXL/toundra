// What the build of libexpat is told, in place of the file its own build scripts write.
#pragma once

// The entities a file declares in its own head are replaced, as they always were.
#define XML_DTD 1
#define XML_GE 1

// The text kept around a place in the file, for the messages of errors.
#define XML_CONTEXT_BYTES 1024
