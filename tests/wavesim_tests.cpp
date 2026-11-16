// Headless tests: no window, no SFML. Usage: wavesim_tests agreement|boundary|omp
#include "world.h"
#include "function_generator.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#ifdef _OPENMP
#include <omp.h>
#endif

static void add_sources(world& w, int cols, int rows)
{
	w.add_generator(sine_generator(w, cols / 3, rows / 3, 64.0f, 0.05f, 0.0f, 1, 99999));
	w.add_generator(sine_generator(w, 2 * cols / 3, 2 * rows / 3, 256.0f, 0.02f, 0.0f, 1, 99999));
	w.add_generator(sine_generator(w, 2 * cols / 3, rows / 3, 256.0f, 0.1f, 0.0f, 1, 99999));
}

struct Diff { double max_abs = 0, peak = 0; };

// compare the newest field (the one just computed) of a and b
static void compare(world& a, world& b, Diff& d)
{
	const auto& fa = a.map[(a.time_index + 1) % 3];
	const auto& fb = b.map[(b.time_index + 1) % 3];
	for (size_t i = 0; i < fa.size(); i++)
	{
		d.max_abs = std::max(d.max_abs, (double)std::fabs(fa[i] - fb[i]));
		d.peak = std::max(d.peak, (double)std::fabs(fa[i]));
	}
}

// 1: CPU and GPU agree over N steps. Grid size is not a multiple of the 256-thread block.
static int agreement()
{
	const int cols = 203, rows = 131, steps = 200;
	const double rel_tol = 1e-5; // of the field's peak magnitude; FP32 + FMA contraction differences
	world cpu(cols, rows, 0.4f, UpdateMethod::Basic), gpu(cols, rows, 0.4f, UpdateMethod::CUDA);
	add_sources(cpu, cols, rows);
	add_sources(gpu, cols, rows);
	Diff d;
	for (int s = 0; s < steps; s++) { cpu.update(); gpu.update(); compare(cpu, gpu, d); }
	std::printf("agreement: %d steps %dx%d max_abs=%.3e peak=%.3e rel=%.3e tol=%.1e\n",
		steps, cols, rows, d.max_abs, d.peak, d.max_abs / d.peak, rel_tol);
	if (d.peak < 1.0) { std::printf("FAIL: field is empty\n"); return 1; }
	return d.max_abs <= rel_tol * d.peak ? 0 : 1;
}

// 2: boundaries. Sources sit on the edge cells; the ghost ring must stay exactly zero after GPU steps,
// the edge cells must match the CPU, and a grid whose cell count is not a block multiple is used
// (the old kernel wrote past the buffer there; that part is only visible under compute-sanitizer).
static int boundary()
{
	const int cols = 1001, rows = 777, steps = 20;
	world cpu(cols, rows, 0.4f, UpdateMethod::Basic), gpu(cols, rows, 0.4f, UpdateMethod::CUDA);
	for (world* w : { &cpu, &gpu })
	{
		w->add_generator(sine_generator(*w, 0, 0, 100.f, 0.05f, 0.f, 1, 99999));
		w->add_generator(sine_generator(*w, cols - 1, rows - 1, 100.f, 0.07f, 0.f, 1, 99999));
	}
	Diff d;
	int bad_ring = 0;
	for (int s = 0; s < steps; s++)
	{
		cpu.update(); gpu.update(); compare(cpu, gpu, d);
		const auto& f = gpu.map[(gpu.time_index + 1) % 3];
		int stride = cols + 2;
		for (int x = 0; x < stride; x++) bad_ring += f[x] != 0 || f[(rows + 1) * stride + x] != 0;
		for (int y = 0; y < rows + 2; y++) bad_ring += f[y * stride] != 0 || f[y * stride + cols + 1] != 0;
	}
	std::printf("boundary: %dx%d ghost-ring nonzero cells=%d max_abs=%.3e peak=%.3e\n", cols, rows, bad_ring, d.max_abs, d.peak);
	return (bad_ring == 0 && d.peak > 1.0 && d.max_abs <= 1e-4 * d.peak) ? 0 : 1;
}

// 3: serial and OpenMP run the same per-cell arithmetic, so they must match bit for bit.
static int omp()
{
#ifdef _OPENMP
	omp_set_num_threads(std::max(4, omp_get_max_threads()));
	std::printf("omp: using %d threads\n", omp_get_max_threads());
#else
	std::printf("omp: built without OpenMP; comparing serial with itself\n");
#endif
	const int cols = 301, rows = 199, steps = 100;
	world a(cols, rows, 0.4f, UpdateMethod::Basic), b(cols, rows, 0.4f, UpdateMethod::Parallel);
	add_sources(a, cols, rows);
	add_sources(b, cols, rows);
	for (int s = 0; s < steps; s++) a.update(), b.update();
	bool same = true;
	for (int i = 0; i < 3; i++)
		same = same && a.map[i].size() == b.map[i].size() &&
			std::memcmp(a.map[i].data(), b.map[i].data(), a.map[i].size() * sizeof(float)) == 0;
	std::printf("omp: serial vs OpenMP bitwise identical after %d steps: %s\n", steps, same ? "yes" : "NO");
	return same ? 0 : 1;
}

// 4: resident GPU buffers give the same field as the per-frame-copy GPU path and the CPU.
static int resident()
{
	const int cols = 203, rows = 131, steps = 200;
	world cpu(cols, rows, 0.4f, UpdateMethod::Basic), old_gpu(cols, rows, 0.4f, UpdateMethod::CUDA),
		res(cols, rows, 0.4f, UpdateMethod::CUDAResident);
	add_sources(cpu, cols, rows);
	add_sources(old_gpu, cols, rows);
	add_sources(res, cols, rows);
	Diff dc, dg;
	for (int s = 0; s < steps; s++) { cpu.update(); old_gpu.update(); res.update(); compare(cpu, res, dc); compare(old_gpu, res, dg); }
	std::printf("resident: %d steps vs cpu max_abs=%.3e, vs old gpu max_abs=%.3e, peak=%.3e\n", steps, dc.max_abs, dg.max_abs, dc.peak);
	return (dc.peak > 1.0 && dc.max_abs <= 1e-5 * dc.peak && dg.max_abs <= 1e-5 * dc.peak) ? 0 : 1;
}

int main(int argc, char** argv)
{
	if (argc < 2) return 2;
	if (!std::strcmp(argv[1], "agreement")) return agreement();
	if (!std::strcmp(argv[1], "boundary")) return boundary();
	if (!std::strcmp(argv[1], "omp")) return omp();
	if (!std::strcmp(argv[1], "resident")) return resident();
	return 2;
}
