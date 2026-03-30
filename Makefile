# ──────────────────────────────────────────────────────────────────────────────
# ForgeHTTP — Makefile
# ──────────────────────────────────────────────────────────────────────────────

CC       = cc
CFLAGS   = -Wall -Wextra -std=c11 -g -O2 -Iinclude -D_GNU_SOURCE
LDFLAGS  = -lpthread

# ─── Source files ─────────────────────────────────────────────────────────

SRCS = src/main.c \
       src/http/http.c \
       src/net/net.c \
       src/router/router.c \
       src/worker/worker.c \
       src/static/static.c

OBJS = $(SRCS:.c=.o)

TEST_SRCS = tests/test_main.c \
            src/http/http.c \
            src/router/router.c \
            src/static/static.c

TEST_OBJS = $(TEST_SRCS:.c=.o)

# ─── Targets ─────────────────────────────────────────────────────────────

.PHONY: all clean test

all: forgehttp

forgehttp: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

test: forgehttp_test
	./forgehttp_test

forgehttp_test: $(TEST_OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

# ─── Implicit rules ──────────────────────────────────────────────────────

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

# ─── Clean ────────────────────────────────────────────────────────────────

clean:
	rm -f $(OBJS) $(TEST_OBJS) forgehttp forgehttp_test
