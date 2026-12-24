#!/bin/bash
# Any arguments are passed on to the compiler, e.g. ./build.sh -DRELEASE_POISON

c++ --version | grep Apple > /dev/null
if [[ $? == 0 ]]; then
    EXTRA_FLAGS="-undefined dynamic_lookup"
else
    EXTRA_FLAGS=""
fi

set -o errexit
cd cpp
c++ -Wall -shared -std=c++20 -fPIC -march=native \
    -Wno-sign-compare \
    -Wshadow \
    -Werror \
    -O3 \
    $(poetry run python -m pybind11 --includes | perl -pe 's/-I/-isystem /g') \
    cpp_boggle.cc trie.cc arena.cc eval_node.cc symmetry.cc \
    -o ../cpp_boggle$(python3-config --extension-suffix) \
    $EXTRA_FLAGS "$@"

# TODO: fix the sign-compare warnings
# For sampling profiling:
#     -g

# For instrumented profiling (instruction counts):
# -fprofile-instr-generate -fcoverage-mapping

# To strip out assertions
#    -DNDEBUG