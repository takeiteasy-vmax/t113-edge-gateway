CC := $(CROSS_COMPILE)gcc
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c11
BUILD ?= build
PREFIX ?= /usr/local

.PHONY: all test clean install
all: $(BUILD)/t113-gateway

$(BUILD):
	mkdir -p $@

$(BUILD)/t113-gateway: src/main.c src/rtu.c src/rtu.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) src/main.c src/rtu.c $(LDFLAGS) -o $@

$(BUILD)/test-rtu: tests/test_rtu.c src/rtu.c src/rtu.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Isrc tests/test_rtu.c src/rtu.c $(LDFLAGS) -o $@

test: all $(BUILD)/test-rtu
	$(BUILD)/test-rtu
	python3 tests/test_gateway.py $(BUILD)/t113-gateway

install: all
	install -D -m 755 $(BUILD)/t113-gateway $(DESTDIR)$(PREFIX)/bin/t113-gateway

clean:
	rm -rf $(BUILD)
