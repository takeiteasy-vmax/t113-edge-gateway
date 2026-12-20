#include "rtu.h"

uint16_t rtu_crc(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xffff;
    while (len--) {
        crc ^= *data++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xa001 : 0);
    }
    return crc;
}

void rtu_request(uint8_t frame[8], uint8_t slave, uint16_t address, uint16_t count)
{
    frame[0] = slave;
    frame[1] = 3;
    frame[2] = address >> 8;
    frame[3] = address & 0xff;
    frame[4] = count >> 8;
    frame[5] = count & 0xff;
    uint16_t crc = rtu_crc(frame, 6);
    frame[6] = crc & 0xff;
    frame[7] = crc >> 8;
}

int rtu_decode(const uint8_t *frame, size_t len, uint8_t slave,
               uint16_t count, uint16_t *values, uint8_t *exception)
{
    if (len < 5 || len > 255 || count < 1 || count > 125 || frame[0] != slave)
        return -1;
    uint16_t crc = rtu_crc(frame, len - 2);
    if (frame[len - 2] != (crc & 0xff) || frame[len - 1] != (crc >> 8))
        return -1;
    if (frame[1] == 0x83 && len == 5) {
        *exception = frame[2];
        return 1;
    }
    if (frame[1] != 3 || frame[2] != count * 2 || len != (size_t)count * 2 + 5)
        return -1;
    for (unsigned i = 0; i < count; ++i)
        values[i] = (uint16_t)((frame[3 + 2 * i] << 8) | frame[4 + 2 * i]);
    return 0;
}
