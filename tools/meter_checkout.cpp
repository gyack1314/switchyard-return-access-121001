#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {
struct Handheld {
    int revision = 1;
    std::string status = "at-desk";
    std::string permit = "-";
    std::string source_phase = "-";
    std::string last = "-";

    void print() const {
        std::cout << "revision=" << revision << " meter=" << status
                  << " permit=" << permit << " phase=" << source_phase << " accepted=" << last << '\n';
    }
};
}

int main(int argc, char** argv) {
    if (argc != 3 && argc != 9) return 2;
    try {
        const std::filesystem::path state_file = argv[1];
        Handheld meter;
        if (std::filesystem::exists(state_file)) {
            std::ifstream in(state_file);
            if (!(in >> meter.revision >> meter.status >> meter.permit >> meter.source_phase >> meter.last)) return 3;
        }
        const std::string operation = argv[2];
        if (operation == "read" && argc == 3) {
            meter.print();
            return 0;
        }
        if (argc != 9) return 2;
        const std::string permit=argv[3], phase=argv[4], order=argv[5], response=argv[8];
        if (response != "moved" && response != "moved-no-reply" && response != "stayed") return 2;
        if (std::stoi(argv[6]) != meter.revision || std::stoi(argv[7]) != meter.revision+1) return 9;
        if (operation == "checkout" && meter.status=="at-desk" && permit!="-" && phase!="-") {
            meter.status="in-use";
            meter.permit=permit;
            meter.source_phase=phase;
        } else if (operation == "return" && meter.status=="in-use" && meter.permit==permit && meter.source_phase==phase) {
            meter.status="at-desk";
        } else {
            return 8;
        }
        if (response=="stayed") return 75;
        meter.last=order;
        ++meter.revision;
        auto tmp=state_file;
        tmp+=".staged";
        {
            std::ofstream out(tmp);
            if (!(out << meter.revision << ' ' << meter.status << ' ' << meter.permit << ' '
                      << meter.source_phase << ' ' << meter.last << '\n')) return 3;
            out.close();
            if (!out) return 3;
        }
        std::filesystem::rename(tmp,state_file);
        if (response=="moved-no-reply") return 75;
        meter.print();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
