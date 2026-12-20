#include "rtu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void checksum(uint8_t *frame, size_t len)
{
    uint16_t crc = rtu_crc(frame, len - 2);
    frame[len - 2] = crc & 0xff;
    frame[len - 1] = crc >> 8;
}

int main(void)
{
    assert(rtu_crc((const uint8_t *)"123456789", 9) == 0x4b37);
    uint8_t request[8];
    const uint8_t expected[] = {1, 3, 0, 0, 0, 10, 0xc5, 0xcd};
    rtu_request(request, 1, 0, 10);
    assert(memcmp(request, expected, sizeof request) == 0);
    uint8_t response[] = {1, 3, 4, 0x12, 0x34, 0xab, 0xcd, 0, 0};
    uint16_t values[125];
    uint8_t exception = 0;
    checksum(response, sizeof response);
    assert(rtu_decode(response, sizeof response, 1, 2, values, &exception) == 0);
    assert(values[0] == 0x1234 && values[1] == 0xabcd);
    assert(rtu_decode(response, sizeof response - 1, 1, 2, values, &exception) == -1);
    assert(rtu_decode(response, sizeof response, 2, 2, values, &exception) == -1);
    response[4] ^= 1;
    assert(rtu_decode(response, sizeof response, 1, 2, values, &exception) == -1);
    uint8_t error[] = {1, 0x83, 2, 0, 0};
    checksum(error, sizeof error);
    assert(rtu_decode(error, sizeof error, 1, 2, values, &exception) == 1 && exception == 2);
    uint8_t maximum[255] = {1, 3, 250};
    checksum(maximum, sizeof maximum);
    assert(rtu_decode(maximum, sizeof maximum, 1, 125, values, &exception) == 0);
    puts("RTU tests passed");
    return 0;
}
