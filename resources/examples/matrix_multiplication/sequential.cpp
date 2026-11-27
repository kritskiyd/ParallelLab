#include <charconv>
#include <cmath>
#include <cstddef>
#include <exception>
#include <iostream>
#include <string_view>
#include <vector>

int main(int argc, char *argv[]) {
    int n = 100;
    if (argc > 1) {
        const std::string_view value(argv[1]);
        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), n);
        if (error != std::errc{} || end != value.data() + value.size() || n < 1 || n > 4096) {
            std::cerr << "N must be an integer between 1 and 4096\n";
            return 2;
        }
    }
    try {
        const auto count = static_cast<std::size_t>(n) * n;
        std::vector<double> a(count), b(count), c(count, 0.0);
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                a[static_cast<std::size_t>(i) * n + j] = 1.0 + (i % 7);
                b[static_cast<std::size_t>(i) * n + j] = 1.0 + (j % 5);
            }
        for (int i = 0; i < n; ++i)
            for (int k = 0; k < n; ++k)
                for (int j = 0; j < n; ++j)
                    c[static_cast<std::size_t>(i) * n + j] +=
                        a[static_cast<std::size_t>(i) * n + k] * b[static_cast<std::size_t>(k) * n + j];
        double checksum = 0.0;
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                const double expected = static_cast<double>(n) * (1 + i % 7) * (1 + j % 5);
                const double actual = c[static_cast<std::size_t>(i) * n + j];
                if (std::abs(actual - expected) > 1e-9) {
                    std::cerr << "Verification failed\n";
                    return 3;
                }
                checksum += actual;
            }
        std::cout << "N=" << n << "\nchecksum=" << checksum << "\nverification=OK\n";
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 4;
    }
    return 0;
}
