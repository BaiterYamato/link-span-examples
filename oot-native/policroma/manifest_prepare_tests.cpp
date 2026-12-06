// Teste opcional: Prepare + ShaderPacks::ApplyPackManifest real (exige nlohmann/json).
#include "bridge_prepare.h"
#include "PackManifest.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
using namespace PolicromaMigration;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "falhou: %s (linha %d)\n", #x, __LINE__); std::exit(1); } } while (0)

// Mesmo grafo de packs/KokiriBloom/shaders/linkspan-v2.json (shaderpack-examples).
static const char* kBloom = R"({
  "version": 2,
  "passes": [
    { "name": "bright", "file": "shaders/bright.hlsl", "divisor": 2, "inputs": ["scene"] },
    { "name": "near-x", "file": "shaders/blur-x.hlsl", "divisor": 2, "inputs": ["bright"] },
    { "name": "near", "file": "shaders/blur-y.hlsl", "divisor": 2, "inputs": ["near-x"] },
    { "name": "downsample", "file": "shaders/downsample.hlsl", "divisor": 4, "inputs": ["near"] },
    { "name": "wide-x", "file": "shaders/blur-x.hlsl", "divisor": 4, "inputs": ["downsample"] },
    { "name": "wide", "file": "shaders/blur-y.hlsl", "divisor": 4, "inputs": ["wide-x"] },
    { "name": "final", "file": "shaders/composite.hlsl", "divisor": 1, "inputs": ["scene", "near", "wide"] }
  ]
})";

static PolicromaText T(const char* s) { return {s, static_cast<uint32_t>(std::char_traits<char>::length(s))}; }

int main() {
    const char* files[] = {"shaders/bright.hlsl", "shaders/blur-x.hlsl", "shaders/blur-y.hlsl", "shaders/downsample.hlsl",
                           "shaders/blur-x.hlsl", "shaders/blur-y.hlsl", "shaders/composite.hlsl"};
    std::vector<PolicromaPass> passes;
    for (const char* f : files)
        passes.push_back(PolicromaPass{{T(f), T("float4 main() : SV_Target { return 0; }")}, 1, {-1, -1, -1, -1}});
    PolicromaProgram program{T("KokiriBloom"), passes.data(), nullptr, nullptr, static_cast<uint32_t>(passes.size()), 0, 0};
    std::vector<ShaderPacks::PassSource> out;
    std::string err;
    const ApplyManifest apply = [](std::string_view text, std::vector<ShaderPacks::PassSource>& s, unsigned v) {
        ShaderPacks::ApplyPackManifest(text, s, v);
    };

    CHECK(Prepare(&program, T(kBloom), 2, apply, out, err));
    CHECK(out.size() == 7);
    const unsigned divisors[] = {2, 2, 2, 4, 4, 4, 1};
    for (size_t i = 0; i < out.size(); ++i)
        CHECK(out[i].divisor == divisors[i]);
    CHECK(out[1].inputs[0] == ShaderPacks::PassOutputInput(0, 0));
    CHECK(out[6].inputs[0] == PolicromaSceneColorInput);
    CHECK(out[6].inputs[1] == ShaderPacks::PassOutputInput(2, 0));
    CHECK(out[6].inputs[2] == ShaderPacks::PassOutputInput(5, 0));
    CHECK(out[6].inputs[3] == ShaderPacks::UnboundInput);

    // Arquivo divergente do manifesto.
    passes[0].source.path = T("shaders/other.hlsl");
    CHECK(!Prepare(&program, T(kBloom), 2, apply, out, err) && err == "Nome ou arquivo de passe inválido." && out.empty());
    passes[0].source.path = T("shaders/bright.hlsl");
    // Número de passes diferente do manifesto.
    program.passCount = 6;
    CHECK(!Prepare(&program, T(kBloom), 2, apply, out, err) && err == "Manifesto v2 incompatível.");
    program.passCount = 7;
    // Manifesto v3 recusado quando a ponte só aceita v2.
    std::string v3 = kBloom;
    v3.replace(v3.find("\"version\": 2"), 12, "\"version\": 3");
    CHECK(!Prepare(&program, T(v3.c_str()), 2, apply, out, err) && err == "Manifesto v2 incompatível.");
    // Dependência futura.
    std::string future = kBloom;
    future.replace(future.find("[\"scene\"] }"), 9, "[\"near\"]");
    CHECK(!Prepare(&program, T(future.c_str()), 2, apply, out, err) &&
          err == "Dependência ausente, futura ou não persistente.");
    std::puts("manifesto KokiriBloom ok");
    return 0;
}
