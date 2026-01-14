#!/bin/bash
# verify_fixed.sh - Build with ASan and run the stress harness to validate fix
set -e
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
cd "$PROJECT_DIR"

echo "Building with ASan..."
make clean > /dev/null 2>&1 || true
make asan

echo "Running stress harness (ASan)..."
# Use smaller runs in CI, adjust env for heavier local testing
ITERATIONS=${ITERATIONS:-50000}
READERS=${READERS:-8}
RUNS=${RUNS:-5}

ITERATIONS=$ITERATIONS READERS=$READERS RUNS=$RUNS ./tests/run.sh

if [ $? -eq 0 ]; then
    echo "Verification PASSED: No UAF detected in ${RUNS} runs"
    exit 0
else
    echo "Verification FAILED: UAF detected"
    exit 1
fi
