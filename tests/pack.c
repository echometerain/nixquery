/* pack: compresses standard input with Brotli, like the published package lists. */
#include <brotli/encode.h>
#include <stdio.h>
#include <stdlib.h>

int main(void) {
  static uint8_t input[1 << 20];
  size_t length = fread(input, 1, sizeof input, stdin);
  size_t packed_length = BrotliEncoderMaxCompressedSize(length);
  uint8_t *packed = malloc(packed_length);
  if (!packed || !BrotliEncoderCompress(5, 22, BROTLI_MODE_TEXT, length, input, &packed_length, packed)) return 1;
  int code = fwrite(packed, 1, packed_length, stdout) == packed_length ? 0 : 1;
  free(packed);
  return code;
}
