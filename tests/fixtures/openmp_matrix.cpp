#include <chrono>
#include <iostream>
#include <omp.h>
#include <string_view>
#include <thread>

int main(int argc, char **argv) {
    constexpr int n = 3;
    const int a[n][n]{{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    const int b[n][n]{{1, 0, 1}, {0, 2, 1}, {3, 0, 1}};
    const int expected[n][n]{{10, 4, 6}, {22, 10, 15}, {34, 16, 24}};
    int product[n][n]{};
    int threads = 0;
#pragma omp parallel
    {
#pragma omp single
        threads = omp_get_num_threads();
#pragma omp for schedule(static)
        for (int row = 0; row < n; ++row)
            for (int col = 0; col < n; ++col)
                for (int k = 0; k < n; ++k)
                    product[row][col] += a[row][k] * b[k][col];
    }
    for (int row = 0; row < n; ++row)
        for (int col = 0; col < n; ++col)
            if (product[row][col] != expected[row][col]) {
                std::cerr << "Incorrect matrix product\n";
                return 1;
            }
    std::cout << "threads=" << threads << "\nverification=OK" << std::endl;
    const std::string_view mode = argc > 2 ? argv[2] : "";
    if (mode == "fail") {
        std::cerr << "Controlled OpenMP failure\n";
        return 17;
    }
    if (mode == "wait")
        for (;;)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
}
