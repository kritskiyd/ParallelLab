#include <cuda_runtime.h>
#include <charconv>
#include <cmath>
#include <iostream>
#include <string_view>
#include <vector>

__global__ void multiply(const double *a, const double *b, double *c, int n) {
    const int row = blockIdx.y * blockDim.y + threadIdx.y;
    const int col = blockIdx.x * blockDim.x + threadIdx.x;
    if (row >= n || col >= n)
        return;
    double value = 0;
    for (int k = 0; k < n; ++k)
        value += a[row * n + k] * b[k * n + col];
    c[row * n + col] = value;
}

struct DeviceMatrix {
    double *data = nullptr;
    ~DeviceMatrix() {
        if (data)
            cudaFree(data);
    }
};

bool checkCuda(cudaError_t status) {
    if (status == cudaSuccess)
        return true;
    std::cerr << cudaGetErrorString(status) << '\n';
    return false;
}

int main(int argc, char **argv) {
    int n = 100;
    if (argc > 1) {
        const std::string_view value(argv[1]);
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), n);
        if (error != std::errc{} || end != value.data() + value.size() || n < 1 || n > 4096) {
            std::cerr << "N must be an integer between 1 and 4096\n";
            return 2;
        }
    }

    const auto count = static_cast<std::size_t>(n) * n;
    const auto bytes = count * sizeof(double);
    std::vector<double> a(count), b(count), c(count);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            a[i * n + j] = 1.0 + (i % 7);
            b[i * n + j] = 1.0 + (j % 5);
        }
    DeviceMatrix gpuA, gpuB, gpuC;
    if (!checkCuda(cudaMalloc(&gpuA.data, bytes)) ||
        !checkCuda(cudaMalloc(&gpuB.data, bytes)) ||
        !checkCuda(cudaMalloc(&gpuC.data, bytes)) ||
        !checkCuda(cudaMemcpy(gpuA.data, a.data(), bytes, cudaMemcpyHostToDevice)) ||
        !checkCuda(cudaMemcpy(gpuB.data, b.data(), bytes, cudaMemcpyHostToDevice)))
        return 4;

    const dim3 block(16, 16);
    const dim3 grid((n + block.x - 1) / block.x, (n + block.y - 1) / block.y);
    multiply<<<grid, block>>>(gpuA.data, gpuB.data, gpuC.data, n);
    if (!checkCuda(cudaGetLastError()) ||
        !checkCuda(cudaMemcpy(c.data(), gpuC.data, bytes, cudaMemcpyDeviceToHost)))
        return 4;

    double checksum = 0;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            const double expected = static_cast<double>(n) * (1 + i % 7) * (1 + j % 5);
            const double actual = c[i * n + j];
            if (!std::isfinite(actual) || std::abs(actual - expected) > 1e-9) {
                std::cerr << "Verification failed\n";
                return 3;
            }
            checksum += actual;
        }
    std::cout << "N=" << n << "\nchecksum=" << checksum << "\nverification=OK\n";
    return 0;
}
