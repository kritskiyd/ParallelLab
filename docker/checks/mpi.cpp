#include <iostream>
#include <mpi.h>

int main(int argc, char *argv[]) {
    MPI_Init(&argc, &argv);
    int rank = 0, size = 0;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);
    const int value = rank + 1;
    int sum = 0;
    MPI_Allreduce(&value, &sum, 1, MPI_INT, MPI_SUM, MPI_COMM_WORLD);
    if (size != 2 || sum != size * (size + 1) / 2) {
        std::cerr << "MPI verification failed on rank " << rank << '\n';
        MPI_Abort(MPI_COMM_WORLD, 1);
        return 1;
    }
    if (rank == 0)
        std::cout << "MPI: ranks=" << size << ", sum=" << sum << ", verification=OK\n";
    MPI_Finalize();
}
