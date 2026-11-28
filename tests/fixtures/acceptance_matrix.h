#pragma once
#include <cstdlib>
#include <iostream>
#include <vector>

struct AcceptanceMatrix {
    explicit AcceptanceMatrix(int dimension)
        : size(dimension), a(size * size), b(size * size), product(size * size) {
        for (int row = 0; row < size; ++row)
            for (int column = 0; column < size; ++column) {
                a[row * size + column] = 1 + row % 7;
                b[row * size + column] = 1 + column % 5;
            }
    }

    void multiplyRow(int row) {
        for (int column = 0; column < size; ++column)
            for (int k = 0; k < size; ++k)
                product[row * size + column] += a[row * size + k] * b[k * size + column];
    }

    int verify() const {
        double checksum = 0;
        for (int row = 0; row < size; ++row)
            for (int column = 0; column < size; ++column) {
                const auto actual = product[row * size + column];
                const auto expected = size * (1 + row % 7) * (1 + column % 5);
                if (actual != expected) {
                    std::cout << "verification=FAIL\n";
                    return 3;
                }
                checksum += actual;
            }
        std::cout << "N=" << size << "\nchecksum=" << checksum << "\nverification=OK\n";
        return 0;
    }

    int size;
    std::vector<double> a, b, product;
};

inline int acceptanceSize(int argc, char **argv) {
    const int size = argc > 1 ? std::atoi(argv[1]) : 0;
    return size >= 1 && size <= 256 ? size : 0;
}
