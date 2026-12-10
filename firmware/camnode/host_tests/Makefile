# Host tests for the camera node firmware. Same shape as
# firmware/p4/host_tests: plain compiler, no framework, no ESP-IDF.
#
#   make -C firmware/camnode/host_tests test
CC ?= cc
CFLAGS ?= -std=c99 -Wall -Wextra -Werror -O2
MAIN = ../main

FW_SRC = $(MAIN)/node_fw_rules.c test_node_fw_rules.c

PHOTO_SRC = $(MAIN)/node_photo_rules.c test_node_photo_rules.c

test_node_fw_rules: $(FW_SRC) $(MAIN)/node_fw_rules.h
	$(CC) $(CFLAGS) -I$(MAIN) $(FW_SRC) -o $@

test_node_photo_rules: $(PHOTO_SRC) $(MAIN)/node_photo_rules.h
	$(CC) $(CFLAGS) -I$(MAIN) $(PHOTO_SRC) -o $@

.PHONY: test test-all clean
test: test_node_fw_rules test_node_photo_rules
	./test_node_fw_rules
	./test_node_photo_rules

test-all: test

clean:
	rm -f test_node_fw_rules test_node_photo_rules
