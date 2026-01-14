# Refcount Race Condition Demo - Makefile
# Cross-platform: Linux, macOS, Windows (MinGW/MSYS2)

# Detect OS
ifeq ($(OS),Windows_NT)
    DETECTED_OS := Windows
    EXE_EXT := .exe
    RM := del /Q 2>nul
    CC ?= gcc
    CFLAGS = -std=c11 -Wall -Wextra -D_WIN32_WINNT=0x0600
    LDFLAGS =
else
    DETECTED_OS := $(shell uname -s)
    EXE_EXT :=
    RM := rm -f
    CC ?= gcc
    CFLAGS = -std=c11 -Wall -Wextra -pedantic -pthread
    LDFLAGS = -pthread
endif

# Optimization: -O1 provides good race window without hiding bugs
OPT_FLAGS = -O1

# Source files
SRCDIR = src
SOURCES = $(SRCDIR)/refobj.c $(SRCDIR)/main.c
HEADERS = $(SRCDIR)/refobj.h $(SRCDIR)/platform.h

# Output
TARGET = refcount_race$(EXE_EXT)

# Default build
.PHONY: all
all: $(TARGET)
	@echo "Detected OS: $(DETECTED_OS)"

$(TARGET): $(SOURCES) $(HEADERS)
	$(CC) $(CFLAGS) $(OPT_FLAGS) -o $@ $(SOURCES) $(LDFLAGS)
	@echo "Built $(TARGET) (standard build)"
ifeq ($(OS),Windows_NT)
	@echo "Run: $(TARGET) or tests\run.bat"
else
	@echo "Run: ./$(TARGET) or ./tests/run.sh"
endif

# AddressSanitizer build (Linux/macOS only)
.PHONY: asan
asan: CFLAGS += -fsanitize=address -fno-omit-frame-pointer -g
asan: LDFLAGS += -fsanitize=address
asan: $(TARGET)
	@echo "Built with AddressSanitizer"

# ThreadSanitizer build (Linux/macOS only)
.PHONY: tsan
tsan: CFLAGS += -fsanitize=thread -fno-omit-frame-pointer -g
tsan: LDFLAGS += -fsanitize=thread
tsan: $(TARGET)
	@echo "Built with ThreadSanitizer"

# UndefinedBehaviorSanitizer build
.PHONY: ubsan
ubsan: CFLAGS += -fsanitize=undefined -fno-omit-frame-pointer -g
ubsan: LDFLAGS += -fsanitize=undefined
ubsan: $(TARGET)
	@echo "Built with UndefinedBehaviorSanitizer"

# Debug build
.PHONY: debug
debug: CFLAGS += -g -O0 -DDEBUG
debug: $(TARGET)
	@echo "Built with debug symbols"

# Clean
.PHONY: clean
clean:
ifeq ($(OS),Windows_NT)
	-$(RM) $(TARGET)
	-$(RM) *.exe
else
	$(RM) $(TARGET)
endif
	@echo "Cleaned build artifacts"

# Help
.PHONY: help
help:
	@echo "Refcount Race Condition Demo"
	@echo ""
	@echo "Targets:"
	@echo "  all    - Build standard binary (default)"
	@echo "  asan   - Build with AddressSanitizer (Linux/macOS)"
	@echo "  tsan   - Build with ThreadSanitizer (Linux/macOS)"
	@echo "  ubsan  - Build with UndefinedBehaviorSanitizer"
	@echo "  debug  - Build with debug symbols, no optimization"
	@echo "  clean  - Remove built files"
	@echo "  help   - Show this message"
	@echo ""
	@echo "Usage:"
	@echo "  make          # Standard build"
	@echo "  make asan     # ASan build (Linux/macOS)"
	@echo ""
	@echo "Running:"
ifeq ($(OS),Windows_NT)
	@echo "  tests\\run.bat"
else
	@echo "  ./tests/run.sh"
endif
