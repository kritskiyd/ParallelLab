#include "acceptance_matrix.h"
#include <mpi.h>

int main(int argc, char **argv) {
    const int size = acceptanceSize(argc, argv);
    if (size == 0)
        return 2;
    MPI_Init(&argc, &argv);
    int rank = 0, workers = 0;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &workers);
    AcceptanceMatrix matrix(size);
    for (int row = rank; row < size; row += workers)
        matrix.multiplyRow(row);
    std::vector<double> reduced(matrix.product.size());
    MPI_Reduce(matrix.product.data(), reduced.data(), size * size, MPI_DOUBLE, MPI_SUM, 0, MPI_COMM_WORLD);
    int status = 0;
    if (rank == 0) {
        std::cout << "ranks=" << workers << '\n';
        matrix.product.swap(reduced);
        status = matrix.verify();
    }
    MPI_Bcast(&status, 1, MPI_INT, 0, MPI_COMM_WORLD);
    MPI_Finalize();
    return status;
}
