# Refcount Race Condition Demo

A minimal C project demonstrating a classic Linux-kernel-style race condition:
a **refcount check-then-use bug** that can lead to **use-after-free (UAF)**.

## Overview

This project intentionally contains a buggy "get-if-alive" pattern commonly found
in kernel code and reference-counted systems:

```c
// FIXED PATTERN (atomic acquire-if-not-zero)
if (refobj_get_if_alive(obj)) {
    /* Safe to use the object; the acquire ensured it is still alive */
    use(obj);
    refobj_release(obj);
}
```

The race occurs when:
1. **Thread A** checks `refcount > 0` (true)
2. **Thread B** decrements `refcount` to 0 and frees the object
3. **Thread A** continues past the check and accesses freed memory

## Platform Support

| Platform | Build | Sanitizers |
|----------|-------|------------|
| Linux    | ✅ GCC/Clang + Make | ✅ ASan, TSan, UBSan |
| macOS    | ✅ Clang + Make | ✅ ASan, TSan, UBSan |
| Windows  | ✅ MinGW/MSYS2 + Make | ⚠️ Limited (no ASan) |

## Building

### Linux / macOS

```bash
make          # Normal build
make asan     # Build with AddressSanitizer (recommended)
make tsan     # Build with ThreadSanitizer
make clean    # Clean build artifacts
```

### Windows (MinGW-w64 / MSYS2)

**Option 1: Using Make (MSYS2/MinGW terminal)**
```bash
make          # Builds refcount_race.exe
```

**Option 2: Direct compilation (Command Prompt or PowerShell)**
```cmd
gcc -std=c11 -Wall -Wextra -D_WIN32_WINNT=0x0600 -O1 -o refcount_race.exe src\refobj.c src\main.c
```

## Running

### Linux / macOS
```bash
./tests/run.sh
```

### Windows
```cmd
tests\run.bat
```

### Manual Run (All Platforms)
```bash
./refcount_race [iterations] [reader_threads]
```

Examples:
```bash
./refcount_race              # Default: 10000 iterations, 4 reader threads
./refcount_race 100000 8     # More stress: 100k iterations, 8 threads
```

On Windows:
```cmd
refcount_race.exe 100000 8
```

## What Flaky Behavior Looks Like

### With AddressSanitizer (Linux/macOS)
```
==12345==ERROR: AddressSanitizer: heap-use-after-free on address 0x...
READ of size 4 at 0x... thread T2
    #0 reader_thread src/main.c:XX
...
freed by thread T1 here:
    #0 free
    #1 refobj_release src/refobj.c:XX
```

### Without Sanitizers (All Platforms)
- Magic value corruption detected: `ASSERTION FAILED: magic == 0xDEADBEEF`
- Segmentation fault / Access violation
- Silent corruption (worst case - no visible failure)

## Increasing Reproduction Probability

The race is timing-dependent. To increase failure rate:

### Linux/macOS
```bash
ITERATIONS=200000 READERS=16 RUNS=10 ./tests/run.sh
```

### Windows
```cmd
set ITERATIONS=200000
set READERS=16
set RUNS=10
tests\run.bat
```

### Tips
1. **More iterations**: More chances for the race window to align
2. **More threads**: More contention on the shared object
3. **Use ASan** (Linux/macOS): Nearly 100% detection when race occurs
4. **CPU stress**: Run with background load

Typical reproduction:
- **Light load**: ~1-5% failure rate per run
- **Heavy stress**: ~10-30% failure rate per run
- **With ASan**: Nearly 100% detection when race occurs

## Project Structure

```
.
├── README.md
├── Makefile
├── src/
│   ├── platform.h  # Cross-platform threading abstraction
│   ├── refobj.h    # Refcounted object interface
│   ├── refobj.c    # Implementation with intentional bug
│   └── main.c      # Multi-threaded stress test
└── tests/
    Cross-Platform Threading
The project uses a platform abstraction layer (`platform.h`) that provides:
- **Linux/macOS**: pthreads, clock_gettime
- **Windows**: Win32 threads (_beginthreadex), QueryPerformanceCounter

### Why It's Flaky
The bug requires a specific interleaving:
1. Reader loads `refcount` and sees > 0
2. Context switch to releaser
3. Releaser decrements to 0 and frees
4. Context switch back to reader
5. Reader accesses freed object

This interleaving depends on OS scheduler timing, making it non-deterministic.

## Windows Setup Guide

### Option 1: MSYS2 (Recommended)
1. Download and install MSYS2 from https://www.msys2.org/
2. Open MSYS2 MinGW 64-bit terminal
3. Install GCC: `pacman -S mingw-w64-x86_64-gcc make`
4. Navigate to project and run `make`

### Option 2: MinGW-w64 Standalone
1. Download MinGW-w64 from https://www.mingw-w64.org/
2. Add to PATH
3. Use Command Prompt to compile directly

### Option 3: WSL (Windows Subsystem for Linux)
1. Install WSL2 with Ubuntu
2. Use Linux instructions above
### Why It's Flaky
The bug requires a specific interleaving:
1. Reader loads `refcount` and sees > 0
2. Context switch to releaser
3. Releaser decrements to 0 and frees
4. Context switch back to reader
5. Reader accesses freed object

This interleaving depends on OS scheduler timing, making it non-deterministic.

## Platform Support

- **Linux**: Full support (tested with GCC and Clang)
- **macOS**: Supported (Clang)
- **Windows (WSL)**: Supported

## License

This code is for educational/testing purposes only.
