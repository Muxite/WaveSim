# Benchmark

Headless: no window, no SFML, no drawing. Needs CMake, a C++17 compiler with OpenMP and the CUDA toolkit.

    cmake -S . -B build -DCMAKE_CUDA_ARCHITECTURES=<your sm, e.g. 120>   # Release / -O3 by default
    cmake --build build -j
    ctest --test-dir build
    ./build/bench/wavesim_bench --repeats 25 --warmup 5 --commit $(git rev-parse HEAD) --out bench/results/$(date +%F).json

For each grid (960x540, 1920x1080, 3840x2160) it reports median, p95, min and max over the repeats, in ms per step:

- `gpu_kernel_only`: the kernel alone on device-resident buffers, timed with cudaEvent.
- `gpu_frame`: `world::update()` on the CUDA path as the app runs it: three cudaMalloc, two host-to-device copies, a memset, the kernel, the copy back and three cudaFree, from pageable host memory. No drawing.
- `gpu_resident_frame`: `UpdateMethod::CUDAResident`: buffers allocated once, pointers rotate between steps, generator cells uploaded one float at a time, and one device-to-host copy of the newest field per frame into pinned (cudaHostRegister) host memory. This is what the app pays after the resident change; `gpu_frame` is kept as the before.
- `cpu_serial`: one thread.
- `cpu_openmp_<N>_threads`: OpenMP over rows with N threads (N = physical cores from `lscpu`, SMT ignored; 8 on the Ryzen 7 3700X).

Before timing, each world runs 200 steps so the field holds a developed wave. Do not form a ratio between `gpu_kernel_only` and the CPU columns and call it the app's speedup: the app pays `gpu_frame`. Run on an idle machine; the JSON records the load average at start and end, and a loaded CPU makes the OpenMP rows slower than they should be.

`results/2026-11-16-resident.json` holds 3 separate runs of the same command and a `summary` (median of the three medians, with the spread of the medians). `results/2026-11-16.json` is the earlier single run on a loaded machine, before the resident path and before the 16-thread row was dropped.

## Results (2026-11-16)

Keeping the three simulation buffers resident on the GPU cut the 4K (3840x2160) frame time from 10.09 ms to 1.28 ms, 7.9x, on an RTX 5070 Ti.

At 4K the resident GPU frame is 3.7x faster than the same update on 8 OpenMP threads (4.69 ms) on an AMD Ryzen 7 3700X with 8 physical cores; at 1080p the grid fits in the CPU's L3 cache and OpenMP is faster (0.17 ms vs 0.32 ms).
