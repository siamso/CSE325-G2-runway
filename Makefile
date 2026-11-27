CC      = gcc
CFLAGS  = -std=c11 -Wall -Wextra -O0 -g -Iinclude
LDLIBS  = -pthread -lrt

BIN     = runway
SRC     = $(wildcard src/*.c)
OBJ     = $(SRC:src/%.c=build/%.o)
HDR     = include/common.h include/monitor.h

.PHONY: all run test clean

all: $(BIN)

$(BIN): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

build/%.o: src/%.c $(HDR) | build
	$(CC) $(CFLAGS) -c $< -o $@

build:
	mkdir -p build

run: $(BIN)
	./$(BIN) --mode=sem

test: $(BIN)
	@fail=0; \
	for m in sem_fifo sem monitor tower; do \
		echo "== mode $$m =="; \
		out=$$(./$(BIN) --mode=$$m) || fail=1; \
		echo "$$out" | grep '^CHECK'; \
	done; \
	if [ $$fail -eq 0 ]; then echo "make test: all CHECKs PASS"; \
	else echo "make test: some CHECK FAILED"; exit 1; fi

clean:
	rm -rf build $(BIN)
	rm -f /dev/shm/cse325_g2_shm /dev/mqueue/cse325_g2_req
