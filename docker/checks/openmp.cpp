#include <concepts>
#include <iostream>
#include <omp.h>

static_assert(std::integral<int>);

int main() {
    int threads = 0;
    int sum = 0;
#pragma omp parallel reduction(+ : sum)
    {
#pragma omp single
        threads = omp_get_num_threads();
#pragma omp for
        for (int i = 1; i <= 1000; ++i)
            sum += i;
    }
    if (threads != 2 || sum != 500500) {
        std::cerr << "OpenMP verification failed: threads=" << threads << ", sum=" << sum << '\n';
        return 1;
    }
    std::cout << "OpenMP: threads=" << threads << ", sum=" << sum << ", verification=OK\n";
}
