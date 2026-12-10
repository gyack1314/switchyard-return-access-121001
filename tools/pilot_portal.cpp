#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    if (argc!=4 && argc!=7) return 2;
    try {
        const std::filesystem::path state_path=argv[1];
        const std::filesystem::path table_path=argv[2];
        const std::string command=argv[3];
        std::string installed_batch="-", terminal="-", permit="-", tag="-", current_case="-";
        if (std::filesystem::exists(state_path)) {
            std::ifstream state(state_path);
            if (!(state>>installed_batch>>terminal>>permit>>tag>>current_case)) return 3;
        }
        if (command=="read" && argc==4) {
            std::cout<<"batch="<<installed_batch<<" site="<<terminal<<" ticket="<<permit
                     <<" acceptance="<<tag<<'\n';
            return 0;
        }
        if (argc!=7) return 2;
        const std::string batch=argv[4], second=argv[5];
        if (command=="arm") {
            if (installed_batch!="-") return 8;
            std::ifstream table(table_path);
            if (!table) return 3;
            std::string h;
            std::getline(table,h);
            std::string line;
            std::string fixture=argv[6];
            bool found=false;
            while (std::getline(table,line)) {
                if (line.starts_with(fixture+","+batch+","+second+",")) {
                    found=true;
                    break;
                }
            }
            if (!found) return 8;
            auto pending=state_path;
            pending+=".pending";
            {
                std::ofstream out(pending);
                if (!(out<<batch<<' '<<second<<" armed qa9-test-v1 "<<fixture<<'\n')) return 3;
                out.close();
                if (!out) return 3;
            }
            std::filesystem::rename(pending,state_path);
            std::cout<<"armed="<<second<<" batch="<<batch<<" acceptance=qa9-test-v1\n";
            return 0;
        }
        if (command!="sample" || batch!=installed_batch || second!=terminal || permit!="armed") return 8;
        double known_at=std::stod(argv[6]);
        std::ifstream table(table_path);
        if (!table) return 3;
        std::string line;
        std::getline(table,line);
        while (std::getline(table,line)) {
            if (!line.starts_with(current_case+","+batch+","+terminal+",")) continue;
            auto i=line.find(',',line.find(',',line.find(',')+1)+1);
            auto j=line.find(',',i+1);
            auto k=line.find(',',j+1);
            if (i==line.npos || j==line.npos || k==line.npos) return 3;
            const auto received=std::stod(line.substr(j+1,k-j-1));
            if (received>known_at) return 4;
            std::cout<<line<<'\n';
            return 0;
        }
        return 8;
    } catch (const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
