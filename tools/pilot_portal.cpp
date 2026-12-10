#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
struct Port {
    std::string batch;
    std::string site;
    std::string received;
    std::filesystem::path device_file;

    bool read(const std::filesystem::path& p) {
        device_file=p;
        std::ifstream state(p);
        return static_cast<bool>(state>>batch>>site);
    }

    std::filesystem::path records() const {
        auto private_file=device_file;
        private_file+=".device";
        return private_file;
    }

    bool arm(const std::string& station) {
        if (site!="-") return false;
        std::ifstream input(records());
        for (std::string line; std::getline(input,line);) {
            if (!line.starts_with(station+",")) continue;
            auto next=device_file;
            next+=".stage";
            {
                std::ofstream out(next);
                out<<batch<<' '<<station<<'\n';
                out.close();
                if (!out) return false;
            }
            std::filesystem::rename(next,device_file);
            return true;
        }
        return false;
    }

    int sample(double at) const {
        std::ifstream input(records());
        for (std::string line; std::getline(input,line);) {
            if (!line.starts_with(site+",")) continue;
            const auto observed=line.find(',');
            const auto received=line.find(',',observed+1);
            const auto result=line.find(',',received+1);
            if (received==line.npos || result==line.npos) return 3;
            if (std::stod(line.substr(received+1,result-received-1))>at) return 4;
            std::cout<<batch<<','<<line<<'\n';
            return 0;
        }
        return 8;
    }
};
}

int main(int argc, char** argv) {
    if (argc<3) return 2;
    try {
        const std::filesystem::path state_path=argv[1];
        const std::string command=argv[2];
        if (command=="fixture-prepare" && argc==6) {
            const std::string batch=argv[3];
            const std::string fixture=argv[5];
            std::ifstream in(argv[4]);
            if (!in || std::filesystem::exists(state_path)) return 3;
            auto private_file=state_path;
            private_file+=".device";
            std::ofstream out(private_file);
            const std::string prefix=fixture+","+batch+",";
            bool wrote=false;
            for (std::string line; std::getline(in,line);) {
                if (!line.starts_with(prefix)) continue;
                out<<line.substr(prefix.size())<<'\n';
                wrote=true;
            }
            out.close();
            if (!out || !wrote) return 3;
            std::ofstream state(state_path);
            state<<batch<<" -\n";
            state.close();
            return state ? 0 : 3;
        }
        Port port;
        if (!port.read(state_path)) return 3;
        if (command=="read" && argc==3) {
            std::cout<<"batch="<<port.batch<<" site="<<port.site
                     <<" acceptance="<<(port.site=="-" ? "-" : "qa9-test-v1")<<'\n';
            return 0;
        }
        if (argc<5 || argv[3]!=port.batch) return 8;
        const std::string station=argv[4];
        if (command=="arm" && argc==5) {
            if (!port.arm(station)) return 8;
            std::cout<<"armed="<<station<<" batch="<<port.batch<<" acceptance=qa9-test-v1\n";
            return 0;
        }
        if (command=="sample" && argc==6 && station==port.site) return port.sample(std::stod(argv[5]));
        return 8;
    } catch (const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
