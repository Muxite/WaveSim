#include "world.h"
#include "calculate_wave_cuda.h"


world::world(int c, int r, float s, UpdateMethod method) : rows(r), cols(c), speed(s), method(method) {
	for (auto i : { 0, 1, 2 })
	{
		// construct a ghost edge of 0s
		map[i] = std::vector<float>((rows + 2) * (cols + 2), 0);
	}
}

world::~world()
{
	if (gpu) cuda_state_destroy(gpu);
}

float& world::get(uint8_t t, int x, int y)
{	
	int stride = cols + 2;
	size_t i = (size_t)(y + 1) * stride + (x + 1);
	if (track_dirty && t == 1) dirty.push_back(i);
	return map[(time_index + t) % 3][i];
}

float world::lap(uint8_t t, int x, int y)
{
	return get(t, x + 1, y) + get(t, x - 1, y) + get(t, x, y + 1) + get(t, x, y - 1) - 4 * get(t, x, y);
}

void world::update()
{
	track_dirty = method == UpdateMethod::CUDAResident;
	for (auto& generator : generators)
	{
		generator(*this, time_index);
	}
	track_dirty = false;

	switch (method)
	{
		case UpdateMethod::CUDA:
			calculate_cuda();
			break;
		case UpdateMethod::CUDAResident:
			calculate_cuda_resident();
			break;
		case UpdateMethod::Parallel:
			calculate_openmp();
			break;
		default:
			calculate_basic();
			break;
	}


	time_index++;
}

// One loop body for both CPU modes: serial (Basic) and OpenMP over rows (Parallel).
static void calculate_cpu(world& w, float speed, bool parallel)
{
	int stride = w.cols + 2;
	const float* prev = w.map[w.time_index % 3].data();
	const float* pres = w.map[(w.time_index + 1) % 3].data();
	float* futu = w.map[(w.time_index + 2) % 3].data();
	int rows = w.rows, cols = w.cols;
	float c2 = speed * speed;

#pragma omp parallel for if(parallel) schedule(static)
	for (int y = 1; y <= rows; y++)
	{
		for (int x = 1; x <= cols; x++)
		{
			int i = y * stride + x;
			float lap = pres[i + 1] + pres[i - 1] + pres[i + stride] + pres[i - stride] - 4 * pres[i];
			futu[i] = 2 * pres[i] - prev[i] + c2 * lap;
		}
	}
}

void world::calculate_basic()
{
	calculate_cpu(*this, speed, false);
}

void world::calculate_openmp()
{
	calculate_cpu(*this, speed, true);
}

void world::calculate_cuda()
{
	calculate_wave_cuda_wrapper(
		map[time_index%3].data(),
		map[(time_index + 1)%3].data(),
		map[(time_index + 2)%3].data(),
		rows,
		cols,
		speed
	);
}

void world::calculate_cuda_resident()
{
	if (!gpu)
		gpu = cuda_state_create(rows, cols, map[0].data(), map[1].data(), map[2].data());
	int pres = (time_index + 1) % 3;
	for (size_t i : dirty)
		cuda_state_set(gpu, pres, i, map[pres][i]); // generators wrote the host copy; send just those cells
	dirty.clear();
	int futu = (time_index + 2) % 3;
	cuda_state_step(gpu, time_index % 3, pres, futu, speed);
	cuda_state_download(gpu, futu); // the one copy per frame: the newest field, for drawing
}

void world::add_generator(std::function<void(world&, int)> generator)
{
	generators.push_back(generator);
}

std::string update_method_to_string(UpdateMethod m) {
	switch (m) {
	case UpdateMethod::Basic: return "CPU (serial)";
	case UpdateMethod::Parallel: return "CPU (OpenMP)";
	case UpdateMethod::CUDA: return "CUDA (GPU Compute)";
	case UpdateMethod::CUDAResident: return "CUDA (resident buffers)";
	default: return "Unknown";
	}
}