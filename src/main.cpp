#include "sim.hpp"
#include <iostream>
int main(int argc,char** argv) {
    try {
        std::filesystem::path config,out="results/run";
        std::vector<std::string> overrides;
        for(int i=1;i<argc;++i) {
            std::string a=argv[i];
            if(a=="--help"||a=="-h") {
                std::cout<<"diameter_sim [--config FILE] [--out DIR] [--set key=value]...\nSee README.md and docs/CONFIG.md.\n";
                return 0;
            }
            if(i+1>=argc)throw std::runtime_error("Missing argument after "+a);
            if(a=="--config")config=argv[++i];
            else if(a=="--out")out=argv[++i];
            else if(a=="--set")overrides.emplace_back(argv[++i]);
            else throw std::runtime_error("Unknown argument: "+a);
        }
        auto c=dra::Config::read(config,overrides);
        dra::Simulator s(c);
        auto m=s.run(out);
        std::cout<<"requests="<<m.total<<" success="<<m.success<<" rejected="<<m.rejected<<" errors="<<m.errors<<" timeouts="<<m.timeouts<<" retries="<<m.retries<<"\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<"Error: "<<e.what()<<'\n';
        return 1;
    }
}
