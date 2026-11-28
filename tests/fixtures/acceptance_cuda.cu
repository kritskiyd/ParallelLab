#include "acceptance_matrix.h"
#include "cuda_runtime.h"

__global__ void multiply(const double *a, const double *b, double *product, int size) {
    const int index = blockIdx.x * blockDim.x + threadIdx.x;
    if (index >= size * size)
        return;
    const int row = index / size;
    const int column = index % size;
    double sum = 0;
    for (int k = 0; k < size; ++k)
        sum += a[row * size + k] * b[k * size + column];
    product[index] = sum;
}

int main(int argc, char **argv) {
    const int size = acceptanceSize(argc, argv);
    if (size == 0)
        return 2;
    AcceptanceMatrix matrix(size);
    const auto bytes = matrix.a.size() * sizeof(double);
    double *a = nullptr;
    double *b = nullptr;
    double *product = nullptr;
    if (cudaMalloc(&a, bytes) != cudaSuccess || cudaMalloc(&b, bytes) != cudaSuccess ||
        cudaMalloc(&product, bytes) != cudaSuccess)
        return 4;
    if (cudaMemcpy(a, matrix.a.data(), bytes, cudaMemcpyHostToDevice) != cudaSuccess ||
        cudaMemcpy(b, matrix.b.data(), bytes, cudaMemcpyHostToDevice) != cudaSuccess)
        return 4;
    const int threads = 16;
    const int blocks = (size * size + threads - 1) / threads;
    multiply<<<blocks, threads>>>(a, b, product, size);
    if (cudaMemcpy(matrix.product.data(), product, bytes, cudaMemcpyDeviceToHost) != cudaSuccess)
        return 4;
    cudaFree(product);
    cudaFree(b);
    cudaFree(a);
    return matrix.verify();
}
