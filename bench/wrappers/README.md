# any and function

`vibes::any` and `vibes::function` keep values of up to 32 bytes inside the object. With GCC, `std::any` has room for 8 bytes and `std::function` for 16, and larger values go to the heap. [bench.cpp](bench.cpp) times both sides of that trade.

```sh
g++ -std=c++20 -O3 -march=native -Iinclude bench/wrappers/bench.cpp -o wrappers && ./wrappers > wrappers.csv
```

- **Where it helps.** Making, copying and destroying values of 17 to 32 bytes, and anything GCC does not keep inside because it cannot be copied byte by byte, such as a `shared_ptr` or a `std::string`.
- **Where it loses.** Large collections of small values, because the objects are bigger: 40 bytes instead of 16 for `any`, 48 instead of 32 for `function`. Moving them around costs more too.
