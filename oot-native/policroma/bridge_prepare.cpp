#include "bridge_prepare.h"
#include <algorithm>
#include <iterator>
namespace PolicromaMigration {
namespace {
bool valid(PolicromaText t, uint32_t limit) { return t.data && t.size > 0 && t.size <= limit; }
std::string copy(PolicromaText t) { return {t.data,t.size}; }
}
bool Prepare(const PolicromaProgram* p, PolicromaText manifest, unsigned version, ApplyManifest apply,
             std::vector<ShaderPacks::PassSource>& output, std::string& error) {
    error.clear(); output.clear();
    const uint32_t maxPasses=version>=3?PolicromaV3MaxPasses:8, maxSource=version>=3?1024*1024:128*1024, maxIncludes=version>=3?64:32;
    if (!p || !valid(p->name,1024) || !p->passes || !p->passCount || p->passCount>maxPasses ||
        p->includeCount>maxIncludes || (p->includeCount&&!p->includes) || p->materialCount>PolicromaMaxMaterials ||
        (p->materialCount&&!p->materials)) { error="Programa Policroma incompatível."; return false; }
    auto includes=std::make_shared<ShaderPacks::IncludeFiles>();
    for(uint32_t i=0;i<p->includeCount;++i) { const auto& s=p->includes[i];
        if(!valid(s.path,160)||!valid(s.text,maxSource)) {error="Include HLSL inválido.";return false;}
        includes->emplace(copy(s.path),copy(s.text)); }
    auto materials=std::make_shared<ShaderPacks::TransmissionMaterials>();
    for(uint32_t i=0;i<p->materialCount;++i) { const auto& s=p->materials[i];
        if(!valid(s.texture,160)){error="Material de transmissão inválido.";return false;}
        ShaderPacks::TransmissionMaterial m{};m.scene=s.scene;m.texture=copy(s.texture);
        std::copy_n(s.tint,4,m.tint.begin());std::copy_n(s.light,4,m.light.begin());materials->push_back(std::move(m)); }
    std::vector<ShaderPacks::PassSource> sources;
    for(uint32_t i=0;i<p->passCount;++i) {const auto& pss=p->passes[i];
        bool legacy=(pss.divisor==1||pss.divisor==2||pss.divisor==4) && (i+1!=p->passCount||pss.divisor==1) &&
            std::all_of(std::begin(pss.inputs),std::end(pss.inputs),[i](int32_t x){return x>=PolicromaScenePointShadowInput&&x<=static_cast<int32_t>(i);});
        if(!valid(pss.source.path,160)||!valid(pss.source.text,maxSource)||(!manifest.data&&!legacy)){error="Passe HLSL inválido.";return false;}
        ShaderPacks::PassSource s;s.file=copy(pss.source.path);s.source=copy(pss.source.text);s.divisor=pss.divisor;
        std::copy_n(pss.inputs,PolicromaMaxInputs,s.inputs.begin());
        if(!includes->empty())s.includes=includes;
        if(!materials->empty())s.transmissionMaterials=materials;
        sources.push_back(std::move(s)); }
    try {
        if(manifest.data) {
            if(!valid(manifest,128*1024)){error="Manifesto v2 inválido.";return false;}
            if(!apply){error="Aplicação do manifesto indisponível.";return false;}
            apply(std::string_view(manifest.data,manifest.size),sources,version);
            for(auto& s:sources) if(!s.vertexFile.empty()) {auto it=includes->find(s.vertexFile);
                if(it==includes->end()){error="Vertex shader ausente nos includes: "+s.vertexFile;return false;}s.vertexSource=it->second;}
        }
        if(!ShaderPacks::ValidPassSources(sources)){error="Grafo de passes inválido.";return false;}
    } catch(const std::exception& ex) {error=ex.what();return false;} catch(...) {error="Falha ao preparar o programa DirectX 11.";return false;}
    output=std::move(sources);return true;
}
}
