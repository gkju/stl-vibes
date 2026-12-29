# docker build -t vibes-switch -f tools/Dockerfile .
FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates clang-18 cmake g++-14 gcc-14 git libclang-18-dev llvm-18-dev make ninja-build pkg-config python3 \
    && rm -rf /var/lib/apt/lists/*
ENV CC=gcc-14 CXX=g++-14 VIBES_IN_DOCKER=1
COPY include /stl-vibes/include
COPY tools/pointers /stl-vibes/tools/pointers
RUN cmake -S /stl-vibes/tools/pointers -B /stl-vibes/build/pointers -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/usr/lib/llvm-18 \
    && cmake --build /stl-vibes/build/pointers --target element-pointers
COPY tools/switch.py /stl-vibes/tools/
RUN git config --system --add safe.directory '*'
ENTRYPOINT ["python3", "/stl-vibes/tools/switch.py"]
