#ifndef RTU_H
#define RTU_H
#include <stddef.h>
#include <stdint.h>

uint16_t rtu_crc(const uint8_t *data, size_t len);
void rtu_request(uint8_t frame[8], uint8_t slave, uint16_t address, uint16_t count);
/* Returns 0 on success, 1 for a Modbus exception, -1 for an invalid frame. */
int rtu_decode(const uint8_t *frame, size_t len, uint8_t slave,
               uint16_t count, uint16_t *values, uint8_t *exception);
#endif
