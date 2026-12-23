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

#include "kppj/jvm_compiler.hpp"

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


/* gera os .class em `dir` e compila o runtime Java junto */
static void build_jvm(kpp::ast::program const &program, std::filesystem::path const &dir)
{
    kppj::jvm_compiler compiler;
    auto classes = compiler.compile(program);
    std::filesystem::create_directories(dir);

    for (auto const &[name, data] : classes)
    {
        std::ofstream file{dir / (name + ".class"), std::ios::binary};
        if (!file.write(reinterpret_cast<char const *>(data.data()), data.size()))
            throw std::runtime_error{"não consegui escrever " + name + ".class"};
    }

    std::string cmd = "\"" KPP_JAVAC "\" " KPP_JAVAC_FLAGS " -d \"" + dir.string() +
                      "\" \"" KPP_RT_DIR "/kpp/Rt.java\"";
    if (std::system(cmd.c_str()) != 0)
        throw std::runtime_error{"failed to compile the Java runtime"};

    std::cout << "compiled: " << dir.string() << "\n"
              << "run: java " KPP_JAVA_FLAGS " -cp " << dir.string() << " Main\n";
}


int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: kppj <file.kpp> [-o output] [-k] [--jvm]\n";
        return 2;
    }

    try
    {
        std::string output;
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

        build_jvm(parse_file(argv[1]), output.empty() ? "out" : output);
        return 0;
    }
    catch (std::exception const &e)
    {
        std::cerr << "kppj: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
