#pragma once
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

// Последовательная модель индексов и памяти из учебного прототипа Критского С. Д.
struct dim3 {
    unsigned int x, y, z;
    constexpr dim3(unsigned int x = 1, unsigned int y = 1, unsigned int z = 1) : x(x), y(y), z(z) {}
};
struct uint3 {
    unsigned int x, y, z;
};
inline uint3 threadIdx{}, blockIdx{};
inline dim3 blockDim{}, gridDim{};

enum cudaError_t {
    cudaSuccess = 0,
    cudaErrorInvalidValue = 1,
    cudaErrorMemoryAllocation = 2,
    cudaErrorInvalidMemcpyDirection = 21
};
enum cudaMemcpyKind {
    cudaMemcpyHostToHost,
    cudaMemcpyHostToDevice,
    cudaMemcpyDeviceToHost,
    cudaMemcpyDeviceToDevice
};

inline cudaError_t cudaMalloc(void **pointer, std::size_t bytes) {
    if (!pointer)
        return cudaErrorInvalidValue;
    *pointer = bytes ? std::malloc(bytes) : nullptr;
    return *pointer || bytes == 0 ? cudaSuccess : cudaErrorMemoryAllocation;
}
template <typename T> cudaError_t cudaMalloc(T **pointer, std::size_t bytes) {
    if (!pointer)
        return cudaErrorInvalidValue;
    void *memory = nullptr;
    const auto result = cudaMalloc(&memory, bytes);
    *pointer = static_cast<T *>(memory);
    return result;
}
inline cudaError_t cudaFree(void *pointer) {
    std::free(pointer);
    return cudaSuccess;
}
inline cudaError_t cudaMemcpy(void *destination, const void *source, std::size_t bytes,
                              cudaMemcpyKind direction) {
    if (direction < cudaMemcpyHostToHost || direction > cudaMemcpyDeviceToDevice)
        return cudaErrorInvalidMemcpyDirection;
    if (bytes == 0)
        return cudaSuccess;
    if (!destination || !source)
        return cudaErrorInvalidValue;
    std::memmove(destination, source, bytes);
    return cudaSuccess;
}
inline cudaError_t cudaDeviceSynchronize() {
    return cudaSuccess;
}

template <typename KernelFunc, typename... Args>
void launchKernel(KernelFunc kernel, dim3 grid, dim3 block, Args... args) {
    const auto valid = [](dim3 dimensions) {
        return dimensions.x >= 1 && dimensions.y >= 1 && dimensions.z >= 1 && dimensions.x <= 65535 &&
               dimensions.y <= 65535 && dimensions.z <= 65535;
    };
    if (!valid(grid) || !valid(block))
        throw std::invalid_argument("Grid and Block axes must be between 1 and 65535");
    const auto gridVolume = 1ULL * grid.x * grid.y * grid.z;
    const auto blockVolume = 1ULL * block.x * block.y * block.z;
    if (blockVolume > 1024 || gridVolume > 16777216 / blockVolume)
        throw std::invalid_argument("CPU mode virtual work-item limit exceeded");
    gridDim = grid;
    blockDim = block;
    for (blockIdx.z = 0; blockIdx.z < grid.z; ++blockIdx.z)
        for (blockIdx.y = 0; blockIdx.y < grid.y; ++blockIdx.y)
            for (blockIdx.x = 0; blockIdx.x < grid.x; ++blockIdx.x)
                for (threadIdx.z = 0; threadIdx.z < block.z; ++threadIdx.z)
                    for (threadIdx.y = 0; threadIdx.y < block.y; ++threadIdx.y)
                        for (threadIdx.x = 0; threadIdx.x < block.x; ++threadIdx.x)
                            kernel(args...);
}
