#include "WebServer.h"
#include <sodium.h>
#include <iostream>
#include <cstdlib>
#ifndef _WIN32
#include <sys/stat.h>
#endif
int main(int argc,char** argv) {
    try {
#ifndef _WIN32
        umask(0077);
#endif
        if(sodium_init()<0)throw std::runtime_error("Cryptography initialization failed.");
        const char* configured=std::getenv("BENCH_DATA_DIR");
        std::filesystem::path directory=configured?configured:DEFAULT_DATA_DIRECTORY;
        Database database(directory);
        if(argc==2&&std::string(argv[1])=="--backup"){std::cout<<database.backup()<<'\n';return 0;}
        int port=std::getenv("BENCH_PORT")?std::stoi(std::getenv("BENCH_PORT")):18080;
        if(port<1024||port>65535)throw std::invalid_argument("BENCH_PORT must be 1024-65535.");
        std::string origin=std::getenv("BENCH_ORIGIN")?std::getenv("BENCH_ORIGIN"):"http://127.0.0.1:"+std::to_string(port);
        WebServer server(database,directory,port,origin);
        std::cout<<"Bench: "<<origin<<"\nData: "<<directory.string()<<"\nFirst login password (if new): data/first-login.txt\n";
        server.run();
    } catch(const std::exception& e){std::cerr<<"Startup failed: "<<e.what()<<'\n';return 1;}
}
