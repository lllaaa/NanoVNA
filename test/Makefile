CC = gcc
CFLAGS = -Wall -Wextra -O2 -I..

test: mu_math_test
	./mu_math_test

mu_math_test: mu_math_test.c ../mu_math.h
	$(CC) $(CFLAGS) -o $@ $< -lm

clean:
	rm -f mu_math_test
.PHONY: test clean
