CC ?= cc
CFLAGS ?= -std=c11 -O2 -Iinclude -Wall -Wextra -Werror -g

CORE_SRCS := src/websc_http.c src/websc_html.c src/websc_retry.c src/websc_redirect.c

.PHONY: test stress neg ubsan release ci clean

test:
	./tests/run_tests.sh

stress:
	RUN_STRESS=1 ./tests/run_tests.sh

neg:
	$(CC) $(CFLAGS) -DSTANDALONE_NEG_STRESS tests/stress_negatives.c $(CORE_SRCS) -lm -o build/neg_stress
	./build/neg_stress

ubsan:
	UBSAN=1 ./tests/run_tests.sh

release:
	mkdir -p build/release
	$(CC) -std=c11 -O3 -Iinclude -Wall -Wextra -Werror src/main.c $(CORE_SRCS) -lm -o build/release/websc
	$(CC) -std=c11 -O3 -Iinclude -Wall -Wextra -Werror tests/test_websc.c $(CORE_SRCS) -lm -o build/release/test_websc
	$(CC) -std=c11 -O3 -Iinclude -Wall -Wextra -Werror tests/stress_websc.c $(CORE_SRCS) -lm -o build/release/stress_websc
	$(CC) -std=c11 -O3 -Iinclude -Wall -Wextra -Werror -DSTANDALONE_NEG_STRESS tests/stress_negatives.c $(CORE_SRCS) -lm -o build/release/stress_negatives

ci: test stress neg ubsan release

clean:
	rm -rf "$HOME/tmp_websc" build out
