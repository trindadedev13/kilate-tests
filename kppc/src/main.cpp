#include <filesystem>
#include <fstream>
#include <ios>
#include <iostream>
#include <string>
#include <cstdlib>

#include <kpp/ast.hpp>
#include <kpp/error.hpp>
#include <kpp/lexer.hpp>
#include <kpp/parser.hpp>

#include "kppc/c_compiler.hpp"

static kpp::ast::program parse_file(std::string const &filename)
{
    auto path = std::filesystem::current_path() / filename;
    if (!std::filesystem::exists(path))
        panic("provided file doesn't exists");

    std::ifstream ifs{path};
    if (!ifs.is_open())
        panic("cannot open filename {}", path.string());

    std::string fc, line;
    while (std::getline(ifs, line))
        fc.append(line + "\n");

    kpp::file_info fi{path, fc};
    kpp::lexer l{fi};
    fi = l.tokenize();

    kpp::parser p{fi};
    auto prog = p.parse();
    return prog;
}


int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: kppc <file.kpp> [-o output] [-k]\n";
        return 2;
    }

    try
    {
        std::string output = "a.out";
        bool keep_c = false;

        for (int i = 2; i < argc; ++i)
        {
            std::string arg = argv[i];

            if (arg == "-o")
            {
                if (++i >= argc)
                    throw std::runtime_error{"-o requires an output file"};

                output = argv[i];
            }
            else if (arg == "-k")
            {
                keep_c = true;
            }
            else
            {
                throw std::runtime_error{"unknown argument: " + arg};
            }
        }

        kppc::c_compiler compiler;
        auto code = compiler.compile(parse_file(argv[1]));

        {
            std::ofstream file{"out.c"};

            if (!(file << code))
                throw std::runtime_error{"não consegui escrever out.c"};
        }

        std::string cmd = "cc out.c " KPP_RT_DIR "/kpp_rt.c -I" KPP_RT_DIR;

        for (auto const &lib : compiler.libs())
            cmd += " -l" + lib;

        cmd += " -o " + output;

        std::cout << cmd << std::endl;

        int status = std::system(cmd.c_str());

        if (status != 0)
            throw std::runtime_error{"failed to compile C"};

        if (!keep_c)
            std::filesystem::remove("out.c");

        std::cout << "compiled: " << output << "\n";

        if (keep_c)
            std::cout << "kept: out.c\n";
    }
    catch (std::exception const &e)
    {
        std::cerr << "kppc: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
