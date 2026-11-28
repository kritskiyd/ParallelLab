#include "acceptance_matrix.h"
#include <omp.h>

int main(int argc, char **argv) {
    const int size = acceptanceSize(argc, argv);
    if (size == 0)
        return 2;
    AcceptanceMatrix matrix(size);
    int workers = 0;
#pragma omp parallel
    {
#pragma omp single
        workers = omp_get_num_threads();
#pragma omp for
        for (int row = 0; row < size; ++row)
            matrix.multiplyRow(row);
    }
    std::cout << "threads=" << workers << '\n';
    return matrix.verify();
}
