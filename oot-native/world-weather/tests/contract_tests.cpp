// world-weather contra o host falso do contrato V1: faixas de tick, interesse, época antiga e unload.
#include "fake_host.h"
#include "weather_core.h"

using namespace fake;

namespace {
world_weather::WeatherFrame ReadWeather(const Host& host) {
    world_weather::WeatherFrame out{};
    const Resource* r = host.FindResource(linkspan_contract::WeatherSnapshotName);
    if (r && r->has && r->published == sizeof(out))
        std::memcpy(&out, r->bytes.data(), sizeof(out));
    return out;
}
} // namespace

int main() {
    // Registro: só no init, duas faixas no oot.play.update, um acquire.
    {
        Host host;
        Mod& mod = host.AddMod(world_weather::ModId);
        world_weather::Provider provider;
        CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); }) == SHIP_NATIVE_OK);
        CHECK(mod.acquireCalls == 1);
        CHECK(host.HookCount(mod, LINKSPAN_OOT_HOOK_PLAY_UPDATE) == 2);
        std::vector<int32_t> priorities;
        for (const auto& h : host.hooks) {
            CHECK(h.mode == SHIP_NATIVE_HOOK_OBSERVE && h.phase == SHIP_NATIVE_HOOK_AFTER);
            priorities.push_back(h.priority);
        }
        CHECK(priorities[0] == LINKSPAN_OOT_TICK_PRIORITY_WIND && priorities[1] == LINKSPAN_OOT_TICK_PRIORITY_SURFACE);
        // Sem interesse não publica.
        host.frame.wind_speed = 120;
        host.frame.wind_direction[0] = 1;
        host.Tick();
        CHECK(provider.Publishes() == 0);
        CHECK(!host.FindResource(linkspan_contract::WeatherSnapshotName)->has);
        // Prefixo do dono é obrigatório para outro nome.
        CHECK(host.FindResource(linkspan_contract::WeatherSnapshotName)->owner == &mod);
    }
    // Ordem de tick: WIND 3000 publica antes do consumidor 2000 ler; SURFACE 0 depois.
    {
        Host host;
        Mod& mod = host.AddMod(world_weather::ModId);
        Mod& consumer = host.AddMod("linkspan.consumer_probe");
        world_weather::Provider provider;
        CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); }) == SHIP_NATIVE_OK);
        linkspan_contract::Snapshots reader;
        uint64_t subscription = 0;
        CHECK(host.Init(consumer, [&](const ShipNativeRuntime* rt) {
            return reader.Acquire(rt) && (subscription = reader.Subscribe(linkspan_contract::WeatherSnapshotName))
                       ? SHIP_NATIVE_OK
                       : SHIP_NATIVE_FAILURE;
        }) == SHIP_NATIVE_OK);
        Probe probe;
        float seenClock = -1, seenSpeed = -1;
        uint64_t seenEpoch = 0;
        probe.onTick = [&]() {
            std::vector<uint8_t> bytes;
            ShipOotSnapshotInfoV1 info;
            if (reader.Read(subscription, bytes, info) == SHIP_NATIVE_OK && bytes.size() == 64) {
                world_weather::WeatherFrame f;
                std::memcpy(&f, bytes.data(), 64);
                seenClock = f.wind.velocityClock[3];
                seenSpeed = f.wind.velocityClock[0];
                seenEpoch = info.scene_epoch;
            }
        };
        linkspan_contract::Hooks probeHooks;
        CHECK(linkspan_contract::AddTick(probeHooks, &consumer.runtime, LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS,
                                         &Probe::Callback, &probe) == SHIP_NATIVE_OK);
        host.frame.wind_speed = 120;
        host.frame.wind_direction[0] = 1;
        host.Tick(); // primeiro tick: reset, relógio 0
        host.trace.clear();
        host.Tick(); // segundo tick: avança um passo
        CHECK(host.trace.size() == 3 && host.trace[0] == world_weather::ModId &&
              host.trace[1] == "linkspan.consumer_probe" && host.trace[2] == world_weather::ModId);
        CHECK(std::fabs(seenClock - WindField::TickSeconds) < 1e-6f); // vento deste tick, sem quadro de atraso
        CHECK(seenSpeed > 0 && seenSpeed <= WindField::MaxSpeed);
        CHECK(seenEpoch == host.epoch);
        CHECK(provider.Publishes() == 4); // duas faixas por tick
        // Época antiga: publish devolve FAILURE e mantém a revisão anterior.
        const uint64_t revision = host.FindResource(linkspan_contract::WeatherSnapshotName)->revision;
        host.envEpoch = host.epoch;
        host.ChangeScene(); // host já na época nova; o environment ainda devolve a antiga
        const unsigned failures = host.publishFailures;
        host.Tick();
        CHECK(host.publishFailures == failures + 2);
        CHECK(host.FindResource(linkspan_contract::WeatherSnapshotName)->revision == revision);
        CHECK(!host.FindResource(linkspan_contract::WeatherSnapshotName)->has); // troca de cena invalidou
        host.envEpoch = 0;
        host.Tick();
        CHECK(host.FindResource(linkspan_contract::WeatherSnapshotName)->has);
        CHECK(ReadWeather(host).wind.velocityClock[3] == 0.0f); // época nova reinicia o relógio
        // Unload: hooks e recurso somem; leitor recebe UNSUPPORTED (valor neutro); release devolve INVALID_ARGUMENT.
        host.Unload(mod);
        provider.Shutdown();
        CHECK(provider.ReleaseStatus() == SHIP_NATIVE_INVALID_ARGUMENT);
        CHECK(host.HookCount(mod) == 0 && !host.FindResource(linkspan_contract::WeatherSnapshotName));
        host.trace.clear();
        seenClock = -1;
        host.Tick();
        CHECK(host.trace.size() == 1 && host.trace[0] == "linkspan.consumer_probe");
        std::vector<uint8_t> bytes;
        ShipOotSnapshotInfoV1 info;
        CHECK(reader.Read(subscription, bytes, info) == SHIP_NATIVE_UNSUPPORTED && seenClock == -1);
    }
    // Interior sem vento fica parado; exterior sem vento ganha brisa; chuva molha só ao ar livre.
    {
        Host host;
        Mod& mod = host.AddMod(world_weather::ModId);
        world_weather::Provider provider;
        CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return provider.Init(rt); }) == SHIP_NATIVE_OK);
        host.graphNames.push_back(linkspan_contract::WeatherSnapshotName); // pack ativo liga o binding b6
        host.frame.wind_direction[2] = 1;
        host.frame.wind_speed = 0;
        host.frame.scene_id = 0x34; // interior
        host.frame.rain = 1;
        for (int i = 0; i < 5; ++i)
            host.Tick();
        CHECK(ReadWeather(host).wind.velocityClock[2] == 0.0f && ReadWeather(host).wet.weather[1] == 0.0f);
        host.ChangeScene();
        host.frame.scene_id = 0x51; // Hyrule Field
        for (int i = 0; i < 40; ++i)
            host.Tick();
        const auto outside = ReadWeather(host);
        CHECK(outside.wind.velocityClock[2] > 0.0f);
        CHECK(outside.wet.weather[0] == 1.0f && outside.wet.weather[1] > 0.0f && outside.wet.windExposure[3] == 1.0f);
        // Pausa congela relógio e umidade.
        host.frame.paused = 1;
        host.Tick();
        CHECK(ReadWeather(host).wind.velocityClock[3] == outside.wind.velocityClock[3]);
        CHECK(ReadWeather(host).wet.weather[1] == outside.wet.weather[1]);
        // Fora de gameplay: sem publicar e sem falha.
        host.frame.paused = 0;
        host.gameplay = false;
        const unsigned before = provider.Publishes();
        host.Tick();
        CHECK(provider.Publishes() == before);
    }
    // Acquire fora do init ou sem serviço: provider recusa a carga.
    {
        Host host;
        Mod& mod = host.AddMod(world_weather::ModId);
        world_weather::Provider outside;
        CHECK(outside.Init(&mod.runtime) == SHIP_NATIVE_UNSUPPORTED);
        host.hasSnapshots = false;
        world_weather::Provider noService;
        CHECK(host.Init(mod, [&](const ShipNativeRuntime* rt) { return noService.Init(rt); }) ==
              SHIP_NATIVE_UNSUPPORTED);
    }
    std::puts("world-weather: contrato ok");
    return 0;
}
