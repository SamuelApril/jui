# Encoding

Portable byte encodings shared by JUI clients. `Base64.cpp` implements RFC 4648
base64 (standard alphabet, padded output, lenient decoding that skips
non-alphabet bytes and stops at `=`). The functions are declared in `<jui.h>`.

`Deflate.cpp` implements RFC 1950 zlib streams around RFC 1951 deflate
(`jui::zlibCompress`, `jui::zlibDecompress`). The decoder follows the
count/symbol table design of Mark Adler's puff reference decoder, checks the
Adler-32 trailer and enforces a caller output limit. The encoder runs greedy
LZ77 over a 32 KiB window with level-dependent hash-chain depth and writes
each 16 Ki-token block as stored, fixed or dynamic Huffman, whichever is
smallest. Code lengths are limited by flattening frequencies until the tree
fits. Record formats can store a 4-byte big-endian length followed by a zlib stream. The caller strips that prefix before passing the stream to the decoder.
