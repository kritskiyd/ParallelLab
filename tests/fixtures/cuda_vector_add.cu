#include "cuda_runtime.h"
#include "device_launch_parameters.h"
#include <stdio.h>

__global__ void add(int* a, int* b, int* c)
{
    int i = threadIdx.x;
    c[i] = a[i] + b[i];
}

int main()
{
    int a[3] = {1, 2, 3};
    int b[3] = {4, 5, 6};
    int c[3] = {0, 0, 0};

    int *d_a, *d_b, *d_c;
    cudaMalloc(&d_a, 3 * sizeof(int));
    cudaMalloc(&d_b, 3 * sizeof(int));
    cudaMalloc(&d_c, 3 * sizeof(int));

    cudaMemcpy(d_a, a, 3 * sizeof(int), cudaMemcpyHostToDevice);
    cudaMemcpy(d_b, b, 3 * sizeof(int), cudaMemcpyHostToDevice);

    add<<<1, 3>>>(d_a, d_b, d_c);
    cudaDeviceSynchronize();

    cudaMemcpy(c, d_c, 3 * sizeof(int), cudaMemcpyDeviceToHost);

    for (int i = 0; i < 3; i++)
        printf("%d ", c[i]);

    cudaFree(d_a);
    cudaFree(d_b);
    cudaFree(d_c);
    return 0;
}
