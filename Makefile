CC       ?= cc
AR       ?= ar
CFLAGS   ?= -std=c11 -O3 -Wall -Wextra -Werror -Iinclude
LDFLAGS  ?=

LIB_SRCS := $(wildcard src/websc_*.c)
LIB_OBJS := $(patsubst src/%.c,build/obj/%.o,$(LIB_SRCS))
LIB_A    := build/libwebsc.a

APP_BIN  := build/release/websc
APP_OBJ  := build/obj/main.o

TEST_SRCS := $(wildcard tests/*.c)
TEST_BINS := $(patsubst tests/%.c,build/tests/%,$(TEST_SRCS))

.PHONY: all release tests net-smoke clean

all: release tests

release: $(APP_BIN)

$(LIB_A): $(LIB_OBJS)
	@mkdir -p $(dir $@)
	$(AR) rcs $@ $^

build/obj/%.o: src/%.c include/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(APP_BIN): $(APP_OBJ) $(LIB_A)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< $(LIB_A) -o $@ $(LDFLAGS)

build/tests/stress_negatives: tests/stress_negatives.c $(LIB_A)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -DSTANDALONE_NEG_STRESS $< $(LIB_A) -o $@ $(LDFLAGS)

build/tests/%: tests/%.c $(LIB_A)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $< $(LIB_A) -o $@ $(LDFLAGS)

tests: $(TEST_BINS)

net-smoke: $(APP_BIN)
	./tests/cli_net_mock_test.sh $(APP_BIN)

clean:
	rm -rf build

.PHONY: net-brutal
net-brutal: $(APP_BIN)
	@BIN="$(APP_BIN)" python3 tests/net_brutal.py
