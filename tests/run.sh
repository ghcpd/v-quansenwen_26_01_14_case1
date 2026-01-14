#!/bin/bash
#
# run.sh - Stress test runner for refcount race condition demo
#
# This script builds and runs the test multiple times to trigger
# the intermittent race condition.
#

set -e

# Configuration
ITERATIONS=${ITERATIONS:-50000}
READERS=${READERS:-8}
RUNS=${RUNS:-10}
BUILD_TYPE=${BUILD_TYPE:-asan}

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

# Get script directory
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"

echo "=============================================="
echo "  Refcount Race Condition Test Runner"
echo "=============================================="
echo ""
echo "Configuration:"
echo "  Iterations per run: $ITERATIONS"
echo "  Reader threads:     $READERS"
echo "  Number of runs:     $RUNS"
echo "  Build type:         $BUILD_TYPE"
echo ""

# Change to project directory
cd "$PROJECT_DIR"

# Build
echo "Building project with $BUILD_TYPE..."
make clean > /dev/null 2>&1 || true
make $BUILD_TYPE
echo ""

# Track results
total_runs=0
failures=0
successes=0

echo "=============================================="
echo "  Running Stress Tests"
echo "=============================================="
echo ""

for ((run=1; run<=RUNS; run++)); do
    echo -n "Run $run/$RUNS: "

    # Run the test and capture output
    set +e
    output=$(./refcount_race $ITERATIONS $READERS 2>&1)
    exit_code=$?
    set -e

    total_runs=$((total_runs + 1))

    if [ $exit_code -ne 0 ]; then
        echo -e "${RED}FAILURE${NC} (UAF detected)"
        failures=$((failures + 1))

        # Show abbreviated output for failures
        echo "  --- Failure Details ---"
        echo "$output" | grep -E "(USE-AFTER-FREE|ASSERTION|AddressSanitizer|ERROR)" | head -5 | sed 's/^/  /'
        echo "  -----------------------"
    else
        echo -e "${GREEN}PASS${NC} (no UAF in this run)"
        successes=$((successes + 1))
    fi
done

echo ""
echo "=============================================="
echo "  Summary"
echo "=============================================="
echo "Total runs:  $total_runs"
echo -e "Failures:    ${RED}$failures${NC}"
echo -e "Successes:   ${GREEN}$successes${NC}"
echo ""

if [ $failures -gt 0 ]; then
    failure_rate=$(echo "scale=1; $failures * 100 / $total_runs" | bc)
    echo -e "${YELLOW}Race condition reproduced in $failures/$total_runs runs ($failure_rate%)${NC}"
    echo ""
    echo "The test correctly demonstrated the check-then-use"
    echo "race condition bug in the refcount handling."
    exit 1
else
    echo -e "${YELLOW}Race not triggered in $total_runs runs${NC}"
    echo ""
    echo "The race is timing-dependent. To increase probability:"
    echo "  ITERATIONS=200000 READERS=16 RUNS=10 ./tests/run.sh"
    echo ""
    echo "Or run under load:"
    echo "  stress -c \$(nproc) &"
    echo "  ./tests/run.sh"
    echo "  killall stress"
    exit 0
fi
