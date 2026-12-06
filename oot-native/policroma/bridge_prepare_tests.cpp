#include "bridge_prepare.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
using namespace PolicromaMigration;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "falhou: %s (linha %d)\n", #x, __LINE__); std::exit(1); } } while (0)
int main(){
 PolicromaText name{"ok",2}, file{"a.hlsl",6}, text{"shader",6}; PolicromaPass pass{{file,text},1,{0,-1,-1,-1}};
 PolicromaProgram p{name,&pass,nullptr,nullptr,1,0,0}; std::vector<ShaderPacks::PassSource> out;std::string err;
 CHECK(Prepare(&p,{},2,nullptr,out,err)&&out.size()==1&&out[0].file=="a.hlsl"&&out[0].inputs[0]==0&&out[0].divisor==1);
 CHECK(!Prepare(nullptr,{},2,nullptr,out,err)&&out.empty());
 pass.divisor=2; CHECK(!Prepare(&p,{},2,nullptr,out,err));pass.divisor=1;
 pass.inputs[0]=1;CHECK(!Prepare(&p,{},2,nullptr,out,err));pass.inputs[0]=0;
 p.includeCount=1;CHECK(!Prepare(&p,{},2,nullptr,out,err));p.includeCount=0;
 // Limites por versão: v2 aceita 8 passes, v3 aceita PolicromaV3MaxPasses.
 std::vector<PolicromaPass> many(PolicromaV3MaxPasses+1, PolicromaPass{{file,text},1,{0,-1,-1,-1}});
 PolicromaProgram big{name,many.data(),nullptr,nullptr,9,0,0};
 CHECK(!Prepare(&big,{},2,nullptr,out,err)&&err=="Programa Policroma incompatível.");
 big.passCount=PolicromaV3MaxPasses+1; CHECK(!Prepare(&big,{},3,nullptr,out,err));
 // Material de transmissão: cópia de cena, textura, tint e light.
 PolicromaMaterial material{}; material.scene=85; material.texture={"tex",3};
 for(int i=0;i<4;++i){material.tint[i]=0.25f*i;material.light[i]=1.0f-0.25f*i;}
 p.materials=&material; p.materialCount=1;
 CHECK(Prepare(&p,{},2,nullptr,out,err)&&out[0].transmissionMaterials&&out[0].transmissionMaterials->size()==1);
 CHECK((*out[0].transmissionMaterials)[0].texture=="tex"&&(*out[0].transmissionMaterials)[0].scene==85&&(*out[0].transmissionMaterials)[0].tint[3]==0.75f);
 p.materialCount=PolicromaMaxMaterials+1; CHECK(!Prepare(&p,{},2,nullptr,out,err)); p.materials=nullptr; p.materialCount=0;
 // Manifesto exige callback e vertex shader presente nos includes.
 PolicromaText manifest{"{}",2};CHECK(!Prepare(&p,manifest,3,nullptr,out,err));
 auto apply=[](std::string_view,std::vector<ShaderPacks::PassSource>& v,unsigned){v[0].vertexFile="missing";};
 CHECK(!Prepare(&p,manifest,3,apply,out,err)&&err.find("Vertex shader")!=std::string::npos);
 PolicromaSource vs{{"v.hlsl",6},{"vertex",6}}; p.includes=&vs; p.includeCount=1;
 auto applyVs=[](std::string_view,std::vector<ShaderPacks::PassSource>& v,unsigned){v[0].vertexFile="v.hlsl";};
 CHECK(Prepare(&p,manifest,3,applyVs,out,err)&&out[0].vertexSource=="vertex"&&out[0].includes&&out[0].includes->size()==1);
 return 0;
}
