local widgets, toggle, ready
local graph, saved
local mounted, external, failLoad
local listCalls, publishCalls
local loadArgs
local profiles = "padrao\tPadrão\ncinema\tCinema\n"

local function call(name, arg)
    if name == "list" then
        listCalls = listCalls + 1
        local internal = mounted and "Link-Span\tKokiriBloom\n" or ""
        local disk = external and "Link-Span\tExterno.zip\n" or ""
        return "ok\n" .. internal .. disk
    end
    if name == "load" then
        loadArgs[#loadArgs + 1] = arg
        if failLoad or arg == "KokiriBloom\nremovido" then return "erro\nDependência ausente." end
        if mounted and (arg == "KokiriBloom" or arg == "KokiriBloom\ncinema") then
            graph = "KokiriBloom"
            local profile = arg:match("\n(.+)$") or "padrao"
            return "ok\n" .. profile .. "\n" .. profiles
        end
        if external and arg == "Externo.zip" then
            graph = arg
            return "ok\n\n"
        end
        return "erro\nPack ausente."
    end
    if name == "off" then
        graph = nil
        return "ok\nShaderpacks desligados."
    end
    error(name)
end

package.preload.ship = function()
    return {
        capabilities = { has = function() return true end },
        native = { has = function(name) return name == "list" end, call = call },
        log = { info = function() end, warn = function() end },
        menu = { register = function(menu)
            publishCalls = publishCalls + 1
            widgets = {}
            for _, widget in ipairs(menu.widgets) do widgets[widget.id] = widget end
        end },
        storage = {
            get = function(key) if key == "shaderpack" then return saved end end,
            set = function(key, value) assert(key == "shaderpack"); saved = value end,
            delete = function(key) assert(key == "shaderpack"); saved = nil end,
        },
        hotkeys = { register = function(id, _, callback)
            assert(id == "policroma_toggle")
            toggle = callback
        end },
        events = { on = function(name, callback)
            assert(name == "game.ready" and not ready)
            ready = callback
        end },
    }
end

local function boot(selection)
    mounted, external, failLoad = false, false, false
    ready, widgets, graph, saved = nil, nil, nil, selection
    listCalls, publishCalls, loadArgs = 0, 0, {}
    assert(call("list", "") == "ok\n")
    listCalls = 0
    dofile(assert(arg[1]))
    toggle()
    assert(ready and not widgets and not graph and saved == selection)
    assert(listCalls == 0 and publishCalls == 0 and #loadArgs == 0)
    mounted = true
    ready()
    assert(listCalls == 1 and publishCalls == 1 and widgets.pack_1.label == "KokiriBloom [Link-Span]")
    print("game.ready recebido com catálogo privado disponível")
end

boot("KokiriBloom\ncinema")
assert(graph == "KokiriBloom" and saved == "KokiriBloom\ncinema")
assert(#loadArgs == 1 and loadArgs[1] == saved)
assert(widgets.profile_cinema.label == "Cinema (ativo)")
ready()
assert(listCalls == 1 and publishCalls == 1 and #loadArgs == 1)
failLoad = true
widgets.reload.on_activate()
assert(graph == "KokiriBloom" and saved == "KokiriBloom\ncinema" and widgets.diagnostic)
failLoad = false
widgets.reload.on_activate()
assert(loadArgs[#loadArgs] == "KokiriBloom\ncinema")
toggle()
assert(graph == nil and saved == nil)
toggle()
assert(graph == "KokiriBloom" and saved == "KokiriBloom\ncinema")

boot("KokiriBloom\nremovido")
assert(#loadArgs == 2 and loadArgs[1] == "KokiriBloom\nremovido" and loadArgs[2] == "KokiriBloom")
assert(graph == "KokiriBloom" and saved == "KokiriBloom\npadrao")

boot(nil)
assert(not graph and not saved and #loadArgs == 0)
external = true
widgets.refresh.on_activate()
assert(widgets.pack_2.label == "Externo.zip [Link-Span]")
widgets.pack_2.on_activate()
assert(graph == "Externo.zip" and saved == graph and widgets.status.label == "Ativo: Externo.zip")
widgets.off.on_activate()
assert(not graph and not saved)

print("policroma_menu: PASS (game.ready, perfil salvo, fallback, repetição, atualização manual, reload e externo)")
