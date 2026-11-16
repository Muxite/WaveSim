#ifndef VECTOR_ADD_H
#define VECTOR_ADD_H

#ifdef __cplusplus
extern "C" {
#endif

void calculate_wave_cuda_wrapper(const float* prev, const float* pres, float* futu, int rows, int cols, float speed);
void calculate_wave_cuda_kernel_times(int rows, int cols, float speed, int warmup, int repeats, float* out_ms);

#ifdef __cplusplus
}
#endif

#endif
