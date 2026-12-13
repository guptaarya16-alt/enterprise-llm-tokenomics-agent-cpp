// generate_usage.cpp - writes the synthetic usage file data/usage.csv.
//
//   generate-usage data/usage.csv
//
// The rows come from tokenomics::generate_scenario_usage() with the fixed seed 42 and a portable
// PRNG (splitmix64), so every compiler and standard library produces the same bytes; a test
// regenerates them and compares them with the committed file. The file is written in binary
// mode so line endings are always "\n".
#include <cstdlib>
#include <exception>
#include <fstream>
#include <iostream>

#include "tokenomics/generator.hpp"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "usage: generate-usage <output.csv>\n";
        return 2;
    }
    try {
        const auto rows = tokenomics::generate_scenario_usage();
        std::ofstream file(argv[1], std::ios::binary);
        file << tokenomics::usage_csv(rows);
        if (!file) {
            std::cerr << "error: cannot write " << argv[1] << '\n';
            return EXIT_FAILURE;
        }
        std::cout << "wrote " << rows.size() << " rows to " << argv[1] << '\n';
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
