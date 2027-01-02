// In every program built for Windows: files and pipes carry the bytes written, as elsewhere. A \n that became \r\n would
// change a file's checksum and break the scripts that Linux tools read.
#include <fcntl.h>
#include <initializer_list>
#include <io.h>
#include <stdlib.h>

static const int bytesAsWritten = [] {
    for (int fd : {0, 1, 2}) _setmode(fd, _O_BINARY);
    return _set_fmode(_O_BINARY);
}();
