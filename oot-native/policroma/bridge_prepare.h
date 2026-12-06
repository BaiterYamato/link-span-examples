#pragma once
#include "PolicromaBridge.h"
#include "PassSource.h"
#include <string>
namespace PolicromaMigration {
// Adaptador isolado, sem chamada de host. A aplicação do manifesto é fornecida pelo chamador.
using ApplyManifest = void (*)(std::string_view, std::vector<ShaderPacks::PassSource>&, unsigned);
bool Prepare(const PolicromaProgram* program, PolicromaText manifest, unsigned maxVersion,
             ApplyManifest apply, std::vector<ShaderPacks::PassSource>& output, std::string& error);
}
