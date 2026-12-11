#include "scene/package.hpp"
#include <fstream>
#include <iostream>
#include <unistd.h>

using namespace ascii_engine;
namespace {
void expect(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f)
{
    try {
        f();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("Invalid package accepted");
}
struct Fixture {
    fs::path root;
    Fixture()
    {
        std::string pattern = (fs::current_path() / "package-test-XXXXXX").string();
        if (!mkdtemp(pattern.data()))
            throw std::runtime_error("mkdtemp failed");
        root = pattern;
    }
    ~Fixture()
    {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};
} // namespace
int main()
{
    try {
        Fixture tmp;
        auto dir = tmp.root / "a";
        fs::create_directory(dir);
        const std::string base = "schema=1\nid='demo'\nname='Demo'\ndescription='Test'\nshader='main.frag'"
                                 "\ninteraction='none'\n";
        auto manifest = [&](const std::string& s) { std::ofstream(dir / "scene.toml") << s; };
        const std::string param =
            "[[parameters]]\nid='gain'\nlabel='Gain'\ntype='float'\ndefault=1.0\nmin=0.0\nmax=2.0\n";
        manifest(base + param);
        rejects([&] { readPackage(dir); });
        std::ofstream(dir / "main.frag")
            << "#include \"a.glsl\"\n#include \"a.glsl\"\nfloat scene(vec2 p){return helper();}\n";
        std::ofstream(dir / "a.glsl") << "float helper(){return param_gain;}\n";
        auto pkg = readPackage(dir);
        expect(!pkg.agents, "Stateless package allocated simulation");
        const std::string simulation = "[simulation]\nkind='swarm-v1'\nseed=19\n"
                                       "[simulation.parameters]\ncount='agents'\n";
        const std::string count = "[[parameters]]\nid='agents'\nlabel='Agents'\n"
                                  "type='int'\ndefault=8\nmin=1\nmax=24\n";
        manifest(base + simulation + count);
        const auto stateful = readPackage(dir);
        expect(stateful.agents && stateful.agents->seed == 19 && stateful.agents->parameters[0] == 0 &&
                   shaderSource(stateful).find("uniform int agentCount") != std::string::npos,
               "Stateful package binding");
        manifest(base + simulation + param);
        rejects([&] { readPackage(dir); });
        auto invalidCount = count;
        invalidCount.replace(invalidCount.find("max=24"), 6, "max=25");
        manifest(base + simulation + invalidCount);
        rejects([&] { readPackage(dir); });
        manifest(base + "[simulation]\nkind='unknown'\nseed=19\n" + count);
        rejects([&] { readPackage(dir); });
        manifest(base + param);
        auto source = shaderSource(pkg);
        expect(source.find("#version") == 0 && source.find("float helper") != std::string::npos &&
                   source.find("float helper") == source.rfind("float helper"),
               "Include expansion");
        expect(pkg.parameters[0].accepts(1.5f) && !pkg.parameters[0].accepts(1) &&
                   !pkg.parameters[0].accepts(3.f),
               "Runtime range/type");
        fs::copy(dir, tmp.root / "b", fs::copy_options::recursive);
        fs::create_directory(tmp.root / "bad");
        expect(discover(tmp.root).at("demo").directory == dir, "Duplicate precedence");
        for (const auto& [from, to] :
             std::vector<std::pair<std::string, std::string>>{{"schema=1", "schema=2"},
                                                              {"id='demo'", "other='demo'"},
                                                              {"type='float'", "type='color'"},
                                                              {"max=2.0", "max=0.5"},
                                                              {"main.frag", "../b/main.frag"},
                                                              {"main.frag", "/tmp/source"}}) {
            auto s = base + param;
            s.replace(s.find(from), from.size(), to);
            manifest(s);
            rejects([&] { readPackage(dir); });
        }
        for (auto bad : {"#include \"main.frag\"", "#include \"missing\"", "#include \"../b/main.frag\"",
                         "#version 300 es"}) {
            std::ofstream(dir / "a.glsl") << bad;
            rejects([&] { shaderSource(pkg); });
        }
        fs::create_symlink(tmp.root / "b/main.frag", dir / "alias");
        std::ofstream(dir / "a.glsl") << "#include \"alias\"";
        rejects([&] { shaderSource(pkg); });
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
