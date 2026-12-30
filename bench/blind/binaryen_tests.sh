#!/bin/bash
# Binaryen's own tests: check.py, each suite as one test, and its lit tests one by one with LLVM's lit and FileCheck. Left out: example and gtest, which need the static library
# and GoogleTest, and wasm-reduce, which works against the clock.
mkdir /tmp/bin && ln -s /usr/bin/FileCheck-21 /tmp/bin/filecheck
rm -f /study/build/study-tests.txt
for suite in version wasm-opt wasm-dis crash dylink ctor-eval wasm-metadce spec lld wasm2js validator unit; do
    (
        mkdir "/tmp/$suite"
        python3 /study/src/check.py --binaryen-bin /study/build/bin --out-dir "/tmp/$suite" --no-abort-on-first-failure --no-torture "$suite" > "/tmp/$suite.log" 2>&1
        code=$?
        echo "$suite $code" >> /study/build/study-tests.txt
        ((code)) && tail -n 5 "/tmp/$suite.log"
    ) &
done
PYTHONPATH=/usr/lib/llvm-21/utils/lit PATH=/tmp/bin:$PATH python3 /study/build/bin/binaryen-lit /study/src/test/lit -q -j 12 --xunit-xml-output /study/build/study-tests.xml
wait
