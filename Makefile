# ============ paths ============
SRC_DIR          = src
BIN_DIR          = bin
LOG_DIR          = log
DOC_DIR          = doc
TESTS_DIR        = tests
PENNFAT_SRC_DIR  = $(SRC_DIR)/pennfat

# ============ toolchain ============
CC       = clang-15
CXX      = clang++-15
CFLAGS   = -g3 -gdwarf-4 -pthread -Wall -Werror -Wno-gnu -O0 --std=gnu2x
CXXFLAGS = -g3 -gdwarf-4 -pthread -Wall -Werror -Wno-gnu -O0 --std=gnu++2b
CPPFLAGS = -I $(SRC_DIR) -I $(PENNFAT_SRC_DIR)

.PHONY: all tests info format clean

# ============ pennfat sources ============
PENNFAT_SRCS := $(wildcard $(PENNFAT_SRC_DIR)/*.c)
PENNFAT_HDRS := $(wildcard $(PENNFAT_SRC_DIR)/*.h)
PENNFAT_OBJS := $(PENNFAT_SRCS:.c=.o)
PENNFAT_BIN  := $(BIN_DIR)/pennfat

# ============ default ============
all: $(PENNFAT_BIN)

# tests that each have their own main()
TEST_MAINS = \
  $(TESTS_DIR)/sched-demo.c \
  $(TESTS_DIR)/test-shell.c \
  $(TESTS_DIR)/test-scheduler.c \
  $(TESTS_DIR)/test-proc-create.c \
  $(TESTS_DIR)/test-sched-switch.c \
  $(TESTS_DIR)/test-prio.c \
  $(TESTS_DIR)/test-shell-sigusr2.c 

# main() for PennOS
MAIN_FILES = $(SRC_DIR)/pennos.c

# standalone PennFAT main()
PENNFAT_MAIN = $(SRC_DIR)/pennfat/pennfat.c
PENNFAT_BIN  = $(BIN_DIR)/pennfat

# to get the executables, remove the .c from the filename and put it in BIN_DIR
EXECS = $(subst $(SRC_DIR),$(BIN_DIR),$(MAIN_FILES:.c=))
TEST_EXECS = $(subst $(TESTS_DIR),$(BIN_DIR),$(TEST_MAINS:.c=))

# srcs = all C files in SRC_DIR that are not listed in MAIN_FILES or PENNFAT_MAIN
SRCS = $(filter-out $(MAIN_FILES) $(PENNFAT_MAIN), \
        $(shell find $(SRC_DIR) -type f -name '*.c'))
HDRS = $(shell find $(SRC_DIR) -type f -name '*.h')
OBJS = $(SRCS:.c=.o)

# Objects needed for standalone PennFAT (no kernel scheduler, no shell)
PENNFAT_OBJS = \
  src/logger.o \
  src/pennfat/k_fs.o \
  src/pennfat/parser.o

TEST_OBJS = $($(wildcard $(TESTS_DIR)/*.c):.c=.o)

all: $(EXECS) $(PENNFAT_BIN)

tests: $(TEST_EXECS)

# PennOS executable (full kernel)
$(EXECS): $(BIN_DIR)/%: $(SRC_DIR)/%.c $(OBJS) $(HDRS)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ $(OBJS) $<

# Standalone PennFAT executable (only FAT-related objs)
$(PENNFAT_BIN): $(PENNFAT_MAIN) $(PENNFAT_OBJS) $(HDRS)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ $(PENNFAT_OBJS) $<

# Test executables
$(TEST_EXECS): $(BIN_DIR)/%: $(TESTS_DIR)/%.c $(OBJS) $(HDRS)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ $(OBJS) $(subst $(BIN_DIR)/,$(TESTS_DIR)/,$@).c

$(BIN_DIR)/test-shell-sigusr2: $(TESTS_DIR)/test-shell-sigusr2.c src/logger.o
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ src/logger.o $(TESTS_DIR)/test-shell-sigusr2.c

%.o: %.c $(HDRS)
	$(CC) $(CFLAGS) $(CPPFLAGS) -o $@ -c $<

%.o: %.cpp $(HDRS)
	$(CXX) $(CXXFLAGS) $(CPPFLAGS) -o $@ -c $<

info:
	$(info MAIN_FILES: $(MAIN_FILES)) \
	$(info PENNFAT_MAIN: $(PENNFAT_MAIN)) \
	$(info EXECS: $(EXECS)) \
	$(info PENNFAT_BIN: $(PENNFAT_BIN)) \
	$(info SRCS: $(SRCS)) \
	$(info HDRS: $(HDRS)) \
	$(info OBJS: $(OBJS)) \
	$(info PENNFAT_OBJS: $(PENNFAT_OBJS)) \
	$(info TEST_MAINS: $(TEST_MAINS)) \
	$(info TEST_EXECS: $(TEST_EXECS))

format:
	clang-format -i --verbose --style=Chromium $(MAIN_FILES) $(PENNFAT_MAIN) $(TEST_MAINS) $(SRCS) $(HDRS)

clean:
	-$(RM) $(OBJS) $(EXECS) $(TEST_EXECS) $(PENNFAT_BIN)
