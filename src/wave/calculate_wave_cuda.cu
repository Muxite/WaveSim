#include "world.h"
#include "calculate_wave_cuda.h"
#include <cuda_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define CUDA_CHECK(call) do { cudaError_t err_ = (call); if (err_ != cudaSuccess) { \
	std::fprintf(stderr, "CUDA error %s at %s:%d: %s\n", cudaGetErrorString(err_), __FILE__, __LINE__, #call); \
	std::abort(); } } while (0)


__global__ void calculate_wave_kernel(const float* prev, const float* pres, float* futu, int rows, int cols, float speed)
{
	int idx = blockIdx.x * blockDim.x + threadIdx.x;
	if (idx >= (rows + 2) * (cols + 2))
		return;

	int x = idx % (cols + 2);
	int y = idx / (cols + 2);

	if (x == 0 || y == 0 || x == cols + 1 || y == rows + 1)
		return;

	int above = (y - 1) * (cols + 2) + x;
	int below = (y + 1) * (cols + 2) + x;
	int left = y * (cols + 2) + (x - 1);
	int right = y * (cols + 2) + (x + 1);

	futu[idx] = 2 * pres[idx] - prev[idx] + speed * speed * (pres[above] + pres[below] + pres[left] + pres[right] - 4 * pres[idx]);
}


void calculate_wave_cuda_wrapper(const float* prev, const float* pres, float* futu, int rows, int cols, float speed)
{
	float* d_prev, * d_pres, * d_futu;

	size_t size = (size_t)(rows + 2) * (cols + 2) * sizeof(float);

	CUDA_CHECK(cudaMalloc((void**)&d_prev, size));
	CUDA_CHECK(cudaMalloc((void**)&d_pres, size));
	CUDA_CHECK(cudaMalloc((void**)&d_futu, size));

	CUDA_CHECK(cudaMemcpy(d_prev, prev, size, cudaMemcpyHostToDevice));
	CUDA_CHECK(cudaMemcpy(d_pres, pres, size, cudaMemcpyHostToDevice));
	// the kernel skips the ghost ring; zero it so the copy back does not write garbage
	CUDA_CHECK(cudaMemset(d_futu, 0, size));

	int num_elements = (rows + 2) * (cols + 2);
	int threads_per_block = 256;
	int blocks = (num_elements + threads_per_block - 1) / threads_per_block;

	calculate_wave_kernel <<<blocks, threads_per_block >>> (
		d_prev,
		d_pres,
		d_futu,
		rows,
		cols,
		speed
	);
	CUDA_CHECK(cudaGetLastError());
	CUDA_CHECK(cudaDeviceSynchronize());
	CUDA_CHECK(cudaMemcpy(futu, d_futu, size, cudaMemcpyDeviceToHost));
	CUDA_CHECK(cudaFree(d_prev));
	CUDA_CHECK(cudaFree(d_pres));
	CUDA_CHECK(cudaFree(d_futu));
}

// Benchmark helper: device buffers are allocated once; only the kernel is timed (cudaEvent), one launch per sample.
void calculate_wave_cuda_kernel_times(int rows, int cols, float speed, int warmup, int repeats, float* out_ms)
{
	float* d[3];
	size_t size = (size_t)(rows + 2) * (cols + 2) * sizeof(float);
	for (int i = 0; i < 3; i++)
	{
		CUDA_CHECK(cudaMalloc((void**)&d[i], size));
		// nonzero data so timing does not depend on all-zero memory
		std::vector<float> h((size_t)(rows + 2) * (cols + 2));
		for (size_t k = 0; k < h.size(); k++) h[k] = (float)((k * 2654435761u) % 1000) * 0.001f;
		CUDA_CHECK(cudaMemcpy(d[i], h.data(), size, cudaMemcpyHostToDevice));
	}
	int num_elements = (rows + 2) * (cols + 2);
	int blocks = (num_elements + 255) / 256;
	cudaEvent_t e0, e1;
	CUDA_CHECK(cudaEventCreate(&e0));
	CUDA_CHECK(cudaEventCreate(&e1));
	for (int i = 0; i < warmup + repeats; i++)
	{
		CUDA_CHECK(cudaEventRecord(e0));
		calculate_wave_kernel <<<blocks, 256 >>> (d[0], d[1], d[2], rows, cols, speed);
		CUDA_CHECK(cudaEventRecord(e1));
		CUDA_CHECK(cudaEventSynchronize(e1));
		CUDA_CHECK(cudaGetLastError());
		if (i >= warmup)
			CUDA_CHECK(cudaEventElapsedTime(&out_ms[i - warmup], e0, e1));
	}
	CUDA_CHECK(cudaEventDestroy(e0));
	CUDA_CHECK(cudaEventDestroy(e1));
	for (int i = 0; i < 3; i++)
		CUDA_CHECK(cudaFree(d[i]));
}

// Resident path: three device buffers live as long as the state; the host buffers are pinned in place.
struct GpuState { float* d[3]; float* host[3]; size_t size; int rows, cols; };

void* cuda_state_create(int rows, int cols, float* host0, float* host1, float* host2)
{
	GpuState* g = new GpuState{ {}, { host0, host1, host2 }, (size_t)(rows + 2) * (cols + 2) * sizeof(float), rows, cols };
	for (int i = 0; i < 3; i++)
	{
		CUDA_CHECK(cudaMalloc((void**)&g->d[i], g->size));
		CUDA_CHECK(cudaMemset(g->d[i], 0, g->size));
		CUDA_CHECK(cudaHostRegister(g->host[i], g->size, cudaHostRegisterDefault));
	}
	return g;
}

void cuda_state_destroy(void* state)
{
	GpuState* g = (GpuState*)state;
	for (int i = 0; i < 3; i++)
	{
		cudaHostUnregister(g->host[i]);
		cudaFree(g->d[i]);
	}
	delete g;
}

void cuda_state_set(void* state, int buf, size_t index, float value)
{
	GpuState* g = (GpuState*)state;
	CUDA_CHECK(cudaMemcpy(g->d[buf] + index, &value, sizeof(float), cudaMemcpyHostToDevice));
}

void cuda_state_step(void* state, int prev, int pres, int futu, float speed)
{
	GpuState* g = (GpuState*)state;
	int num_elements = (g->rows + 2) * (g->cols + 2);
	calculate_wave_kernel <<<(num_elements + 255) / 256, 256 >>> (g->d[prev], g->d[pres], g->d[futu], g->rows, g->cols, speed);
	CUDA_CHECK(cudaGetLastError());
}

void cuda_state_download(void* state, int buf)
{
	GpuState* g = (GpuState*)state;
	CUDA_CHECK(cudaMemcpy(g->host[buf], g->d[buf], g->size, cudaMemcpyDeviceToHost));
}
