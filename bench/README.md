# Benchmark

Headless: no window, no SFML, no drawing. Needs CMake, a C++17 compiler with OpenMP and the CUDA toolkit.

    cmake -S . -B build -DCMAKE_CUDA_ARCHITECTURES=<your sm, e.g. 120>   # Release / -O3 by default
    cmake --build build -j
    ctest --test-dir build
    ./build/bench/wavesim_bench --repeats 25 --warmup 5 --commit $(git rev-parse HEAD) --out bench/results/$(date +%F).json

For each grid (960x540, 1920x1080, 3840x2160) it reports median, p95, min and max over the repeats, in ms per step:

- `gpu_kernel_only`: the kernel alone on device-resident buffers, timed with cudaEvent.
- `gpu_frame`: `world::update()` on the CUDA path as the app runs it: three cudaMalloc, two host-to-device copies, a memset, the kernel, the copy back and three cudaFree, from pageable host memory. No drawing.
- `cpu_serial`: one thread.
- `cpu_openmp_<N>_threads`: OpenMP over rows with N threads (`omp_get_max_threads()` and 8, the physical cores).

Before timing, each world runs 200 steps so the field holds a developed wave. Do not form a ratio between `gpu_kernel_only` and the CPU columns and call it the app's speedup: the app pays `gpu_frame`. Run on an idle machine; the JSON records the load average at start and end, and a loaded CPU makes the OpenMP rows slower than they should be.
