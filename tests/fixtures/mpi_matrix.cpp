#include <chrono>
#include <fstream>
#include <iostream>
#include <mpi.h>
#include <string>
#include <string_view>
#include <thread>

int main(int argc, char **argv) {
    if (MPI_Init(&argc, &argv) != MPI_SUCCESS)
        return 1;
    int rank = 0, size = 0;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &size);

    constexpr int n = 3;
    const int a[n][n]{{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    const int b[n][n]{{1, 0, 1}, {0, 2, 1}, {3, 0, 1}};
    const int expected[n * n]{10, 4, 6, 22, 10, 15, 34, 16, 24};
    int partial[n * n]{}, product[n * n]{};
    for (int row = rank; row < n; row += size)
        for (int col = 0; col < n; ++col)
            for (int k = 0; k < n; ++k)
                partial[row * n + col] += a[row][k] * b[k][col];
    MPI_Allreduce(partial, product, n * n, MPI_INT, MPI_SUM, MPI_COMM_WORLD);
    if (argc > 2 && std::string_view(argv[2]) == "verify-stop") {
        const auto rankPrefix = "rank-" + std::to_string(rank);
        std::ofstream(rankPrefix + "-ready") << "ready";
        while (!std::ifstream("check-ranks.flag").good())
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        std::ofstream(rankPrefix + "-survived") << "alive";
        return 4;
    }
    MPI_Finalize();

    for (int i = 0; i < n * n; ++i)
        if (product[i] != expected[i]) {
            std::cerr << "Incorrect matrix product on rank " << rank << '\n';
            return 2;
        }
    if (rank == 0)
        std::cout << "ranks=" << size << "\nverification=OK\n";
}
