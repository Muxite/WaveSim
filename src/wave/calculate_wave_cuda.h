#ifndef VECTOR_ADD_H
#define VECTOR_ADD_H

#include <cstddef>

#ifdef __cplusplus
extern "C" {
#endif

void calculate_wave_cuda_wrapper(const float* prev, const float* pres, float* futu, int rows, int cols, float speed);
void calculate_wave_cuda_kernel_times(int rows, int cols, float speed, int warmup, int repeats, float* out_ms);

void* cuda_state_create(int rows, int cols, float* host0, float* host1, float* host2);
void cuda_state_destroy(void* state);
void cuda_state_set(void* state, int buf, size_t index, float value);
void cuda_state_step(void* state, int prev, int pres, int futu, float speed);
void cuda_state_download(void* state, int buf);

#ifdef __cplusplus
}
#endif

#endif
