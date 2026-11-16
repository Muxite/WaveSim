// Headless benchmark. Usage: wavesim_bench [--repeats N] [--warmup N] [--commit HASH] [--out FILE.json]
#include "world.h"
#include "function_generator.h"
#include "calculate_wave_cuda.h"
#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#include <vector>
#ifdef _OPENMP
#include <omp.h>
#endif

using clk = std::chrono::steady_clock;
static const int FIELD_STEPS = 200; // steps run before timing so the field holds a developed wave, as in the app

struct Stats { double median, p95, min, max; };

static Stats stats(std::vector<double> v)
{
	std::sort(v.begin(), v.end());
	size_t n = v.size();
	double med = n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
	size_t k = (size_t)std::ceil(0.95 * n); // nearest rank
	return { med, v[k - 1], v.front(), v.back() };
}

static std::string sh(const char* cmd)
{
	std::string out;
	if (FILE* p = popen(cmd, "r")) { char b[256]; while (std::fgets(b, sizeof b, p)) out += b; pclose(p); }
	while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
	return out;
}

static std::string cpu_model()
{
	return sh("grep -m1 'model name' /proc/cpuinfo | cut -d: -f2- | sed 's/^ *//'");
}

static std::string esc(const std::string& s)
{
	std::string o;
	for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
	return o;
}

static void fill_world(world& w, int cols, int rows)
{
	w.add_generator(sine_generator(w, cols / 3, rows / 3, 64.0f, 0.05f, 0.0f, 1, 99999));
	w.add_generator(sine_generator(w, 2 * cols / 3, 2 * rows / 3, 256.0f, 0.02f, 0.0f, 1, 99999));
	w.add_generator(sine_generator(w, 2 * cols / 3, rows / 3, 256.0f, 0.1f, 0.0f, 1, 99999));
}

// ms per world::update() including generators; the world is warmed up so the field is not all zeros.
static std::vector<double> time_updates(UpdateMethod m, int cols, int rows, int warmup, int repeats)
{
	world w(cols, rows, 0.4f, m);
	fill_world(w, cols, rows);
	for (int i = 0; i < FIELD_STEPS + warmup; i++) w.update();
	std::vector<double> ms;
	for (int i = 0; i < repeats; i++)
	{
		auto t0 = clk::now();
		w.update();
		auto t1 = clk::now();
		ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
	}
	return ms;
}

static std::string json_stats(const char* name, const Stats& s, const std::string& extra = "")
{
	char b[512];
	std::snprintf(b, sizeof b, "\"%s\": {\"median_ms\": %.4f, \"p95_ms\": %.4f, \"min_ms\": %.4f, \"max_ms\": %.4f%s}",
		name, s.median, s.p95, s.min, s.max, extra.c_str());
	return b;
}

int main(int argc, char** argv)
{
	int repeats = 25, warmup = 5;
	std::string commit = "unknown", out;
	std::string cmd;
	for (int i = 0; i < argc; i++) { cmd += argv[i]; cmd += ' '; }
	for (int i = 1; i + 1 < argc; i += 2)
	{
		if (!std::strcmp(argv[i], "--repeats")) repeats = std::atoi(argv[i + 1]);
		else if (!std::strcmp(argv[i], "--warmup")) warmup = std::atoi(argv[i + 1]);
		else if (!std::strcmp(argv[i], "--commit")) commit = argv[i + 1];
		else if (!std::strcmp(argv[i], "--out")) out = argv[i + 1];
	}
	if (repeats < 20) { std::fprintf(stderr, "need --repeats >= 20\n"); return 2; }

	int max_threads = 1;
#ifdef _OPENMP
	max_threads = omp_get_max_threads();
#endif
	int physical = std::atoi(sh("lscpu -p=Core,Socket | grep -v '^#' | sort -u | wc -l").c_str());
	std::vector<int> thread_counts = { physical > 0 ? physical : max_threads }; // physical cores, SMT ignored

	const int grids[][2] = { { 960, 540 }, { 1920, 1080 }, { 3840, 2160 } };

	std::string j = "{\n";
	j += "  \"date\": \"" + sh("date -u +%Y-%m-%dT%H:%M:%SZ") + "\",\n";
	j += "  \"commit\": \"" + commit + "\",\n";
	j += "  \"command\": \"" + esc(cmd) + "\",\n";
	j += "  \"repeats\": " + std::to_string(repeats) + ", \"warmup\": " + std::to_string(warmup) + ",\n";
	j += "  \"hardware\": {\"gpu\": \"" + esc(sh("nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv,noheader")) +
		"\", \"gpu_state_at_start\": \"" + esc(sh("nvidia-smi --query-gpu=utilization.gpu,memory.used,clocks.sm,clocks.max.sm,power.draw --format=csv,noheader")) +
		"\", \"loadavg_at_start\": \"" + esc(sh("cut -d' ' -f1-3 /proc/loadavg")) + "\", \"cpu\": \"" + esc(cpu_model()) + "\", \"logical_cpus\": " + std::to_string(std::thread::hardware_concurrency()) +
		", \"physical_cores\": " + sh("lscpu -p=Core,Socket | grep -v '^#' | sort -u | wc -l") + "},\n";
	j += "  \"build\": {\"type\": \"" WS_BUILD_TYPE "\", \"cxx\": \"" WS_COMPILER "\", \"cxx_flags\": \"" + esc(WS_CXX_FLAGS) +
		"\", \"nvcc\": \"" WS_NVCC "\", \"cuda_flags\": \"" + esc(WS_CUDA_FLAGS) + "\", \"cuda_arch\": \"" WS_CUDA_ARCH "\", \"openmp\": " +
#ifdef _OPENMP
		"true"
#else
		"false"
#endif
		", \"omp_max_threads\": " + std::to_string(max_threads) + "},\n";
	j += "  \"notes\": \"gpu_frame = world::update() on the CUDA path as the app runs it: 3 cudaMalloc, 2 H2D copies, memset, kernel, D2H copy, 3 cudaFree, pageable host memory; no SFML draw or display. gpu_resident_frame = CUDAResident update: buffers allocated once, pointers rotate, generator cells uploaded individually, one D2H copy of the newest field into pinned (registered) host memory. gpu_kernel = kernel only, device-resident, cudaEvent. All floats FP32.\",\n";
	j += "  \"grids\": [\n";

	for (size_t g = 0; g < sizeof grids / sizeof grids[0]; g++)
	{
		int cols = grids[g][0], rows = grids[g][1];
		std::fprintf(stderr, "grid %dx%d\n", cols, rows);
		std::vector<float> kms(repeats);
		calculate_wave_cuda_kernel_times(rows, cols, 0.4f, warmup, repeats, kms.data());
		std::vector<double> kd(kms.begin(), kms.end());
		auto gpu_frame = time_updates(UpdateMethod::CUDA, cols, rows, warmup, repeats);
		auto resident = time_updates(UpdateMethod::CUDAResident, cols, rows, warmup, repeats);
		auto serial = time_updates(UpdateMethod::Basic, cols, rows, warmup, repeats);

		j += "    {\"cols\": " + std::to_string(cols) + ", \"rows\": " + std::to_string(rows) + ",\n      ";
		j += json_stats("gpu_kernel_only", stats(kd)) + ",\n      ";
		j += json_stats("gpu_frame", stats(gpu_frame)) + ",\n      ";
		j += json_stats("gpu_resident_frame", stats(resident)) + ",\n      ";
		j += json_stats("cpu_serial", stats(serial));
		for (int t : thread_counts)
		{
#ifdef _OPENMP
			omp_set_num_threads(t);
#endif
			auto par = time_updates(UpdateMethod::Parallel, cols, rows, warmup, repeats);
			j += ",\n      " + json_stats(("cpu_openmp_" + std::to_string(t) + "_threads").c_str(), stats(par), ", \"threads\": " + std::to_string(t));
		}
		j += g + 1 < sizeof grids / sizeof grids[0] ? "\n    },\n" : "\n    }\n";
	}
	j += "  ],\n  \"loadavg_at_end\": \"" + esc(sh("cut -d' ' -f1-3 /proc/loadavg")) + "\"\n}\n";
	if (out.empty()) std::fputs(j.c_str(), stdout);
	else { std::ofstream(out) << j; std::fprintf(stderr, "wrote %s\n", out.c_str()); }
	return 0;
}
