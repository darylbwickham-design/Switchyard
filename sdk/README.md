# Switchyard native plugin SDK v1

The SDK supports [offline game templates](switchyard/forge.h), [editor commands](switchyard/plugin.h) and [runtime predicates](switchyard/rule_plugin.h). The [Windows kit](../Distribution.md) includes the three sample DLLs in `sdk\bin`. To rebuild just the plugins, open a Visual Studio 2022 developer shell at the repository root. The SDK builds separately from the engine.

```powershell
cmake -S sdk -B build/sdk -G "Visual Studio 17 2022" -A x64
cmake --build build/sdk --config Release
```

In Studio open **Project → Load editor plugin**, select the resulting `yard_report.dll`, then run **Project → Report yard size**. It reads the selected project's title, dimensions and object count and sends a result to the Studio status line. **Project → Raise center cell** applies a terrain transaction, which can be undone from the normal toolbar. The example source is [yard_report.cpp](examples/yard_report.cpp).

## Generate a game with a C++ plugin

Forge runs a template builder in a separate, explicitly launched process. A plugin can generate maps, unit definitions, scripted setup and objectives for the built-in RTS, party adventure, settlement, custom rules and turn-based tactics modes. After generation, creators can edit the levels, menus and campaign links in Studio. A Forge template uses the engine's existing rules. Adding new per-tick behavior requires an engine change or a supported gameplay extension.

**Use only native DLLs you trust.** Both listing and baking execute DLL code with your account's permissions. The process provides no sandbox. Studio and Game do not automatically load template DLLs. The example creates no runtime plugin dependency.

Run these commands from the installed toolkit root. Choose new output folders for each run.

```powershell
.\bin\syforge.exe list .\sdk\bin\forge_templates.dll
.\bin\syforge.exe bake .\sdk\bin\forge_templates.dll amber-crossing .\AmberSource
.\bin\sy.exe game-test .\AmberSource\game.sycampaign .\sdk\examples\amber.orders
.\bin\sy.exe campaign-export .\AmberSource\game.sycampaign .\bin\Game.exe .\AmberRelease
```

Open `AmberSource\game.sycampaign` in Studio to change the game, or start `AmberRelease\Game.exe` to play. The [winning input file](examples/amber.orders) visits the ferry, builds a town, fights the sentry and collects ore. Expect `campaign=victory`. For an RTS-only game, bake `salt-delta` instead.

### Write a template builder

Start from [forge_templates.cpp](examples/forge_templates.cpp). Include [forge.h](switchyard/forge.h) and compile for Windows x64 with `SY_BUILD_PLUGIN`. The DLL exports `sy_forge_query` with C linkage. Check ABI and output size, then return a catalog of 1–64 templates with unique IDs of up to 64 lowercase ASCII letters, digits, hyphens or underscores. Each template provides a UTF-8 title and a synchronous build function. Keep catalog records, strings and function pointers valid until DLL unload.

Each callback returns 1 for success and 0 for failure. Pass `host->context` as the first argument. Stop on failure. The host copies strings immediately and rejects the full bake after a failed callback. Set each record's `struct_size` to its v1 size. Keep the host pointer within the build call and keep exceptions inside your own module.

| Call | What to supply |
|---|---|
| `level` | Start a chapter with a mode, title, briefing and dimensions from 1 to 256 on each axis. Supply up to 64 chapters in order. Victory advances and defeat retries. Edit branches later in the campaign. |
| `paint` | Give the top left cell and width and height in cells. Elevation is 0–7. Surface 0 is plain dirt. IDs 1–3072 use the designer's terrain catalog. Later rectangles replace earlier ones. |
| `faction`, `strategy` | Define both sides, 0 and 1, with names and starting credits. Configure fog, build radius and AI attack group size. |
| `add_type` | Supply a unique positive ID, role, economy and combat stats, power, faction, producer, prerequisite, model and behavior. Use faction −1 for shared types. Ground structures need zero speed. A mobile unit needs a factory ID and speed 1–128 in 1/256-cell units per tick. Model 0 chooses a default and positive IDs run to 5120. See [behavior combinations](../Behaviors.md). |
| `deploy`, `ore` | Place starting units by side and type ID. Give each faction a headquarters. Place deposits separately. Deployment order determines runtime actor IDs starting at 1. |
| `goal` | Set a headquarters, area hold, harvest, extraction, survival or destroy objective. Use the goal enum, center, radius, amount, deadline and target type. Time values are in ticks at 20 per second. Zero deadline disables timeout. |
| `scene` | Set target, initial budget and month or turn limit. Adventure needs collectible items and an exit. Settlement needs a town hall. Tactics needs a leader and an enemy. |
| `add_kind`, `place` | Register named scene object kinds, including a model ID 1–5120, role, health, strength, price, range and dialogue. Refer to each kind by its zero-based registration index. Place it on dry land with heading 0–7. |

Forge validates all chapters, saves them to a staging folder, then publishes a fresh folder with the manifest, title menu, maps and lighting settings. Existing destinations are refused. The `genre_plugin` test removes its temporary DLL before replaying the generated games, exports the mixed campaign, moves the folder and verifies identical results.

### Add scene logic from C++

The optional v1 story extension appends two callbacks to the host table. Existing v1 binaries keep the same prefix and catalog layout. New plugins must check `SY_FORGE_HAS_STORY(host)` before reading the added fields or requesting `SYF_CUSTOM`. Check table size as a minimum capacity, allowing later extensions.

Use `story_goal` for the starting objective and `story_rule` to append up to 256 rules in evaluation order. These calls work for adventure, settlement, tactics and custom scenes. Custom requires a leader and leaves the win condition to the author. Use `goal` for RTS levels.

Each rule matches an event, a cell and an object kind. Supply (−1,−1) for any cell and −1 for any kind. The comparison checks variable 0–31 against a signed value. Slots 0–15 reset each level. Slots 16–31 carry forward when a chapter is won and are stored in the campaign checkpoint. A successful rule can change the same variable, update the objective, end the game, remove an object at a specified cell or adjust the budget. The once flag accepts 1 for a single successful activation or 0 for repeatable actions. See [Scene rules](../Story.md) for timing and examples.

Save this complete C++20 plugin as `pier.cpp`. It creates a noncombat game where the player rings a bell and walks to the pier.

```cpp
#include <switchyard/forge.h>

static SY_ForgeResult SY_FORGE_CALL build(const SY_ForgeHostV1* h) {
    if (!SY_FORGE_HAS_STORY(h)) return 0;
    auto* c = h->context;
    const SY_ForgeKindV1 walker{sizeof(SY_ForgeKindV1),"Keeper",SYF_LEADER,2682,100,1,0,1,""};
    const SY_ForgeKindV1 bell{sizeof(SY_ForgeKindV1),"Bell",SYF_RESIDENT,3588,10,1,0,1,"A bell rings."};
    const SY_ForgeRuleV1 rules[]{
        {sizeof(SY_ForgeRuleV1),SYF_ON_USE,5,4,1,0,SYF_ALWAYS,0,SYF_SET_VAR,1,0,0,1,""},
        {sizeof(SY_ForgeRuleV1),SYF_ON_USE,5,4,1,0,SYF_EQUAL,1,SYF_SET_OBJECTIVE,0,0,0,1,"Reach the pier at 11,4"},
        {sizeof(SY_ForgeRuleV1),SYF_ON_ENTER,11,4,0,0,SYF_EQUAL,1,SYF_WIN,0,0,0,1,"All aboard."}
    };
    if (!h->level(c,SYF_CUSTOM,"The Pier","Ring the bell, then walk to the pier.",16,10) ||
        !h->story_goal(c,"Ring the bell") || !h->paint(c,3,4,9,1,1601,0) ||
        !h->add_kind(c,&walker) || !h->add_kind(c,&bell) ||
        !h->place(c,0,3,4,0) || !h->place(c,1,5,4,0)) return 0;
    for (const auto& r : rules) if (!h->story_rule(c,&r)) return 0;
    return 1;
}

extern "C" SY_FORGE_EXPORT SY_ForgeResult SY_FORGE_CALL sy_forge_query(
        uint32_t abi, SY_ForgeCatalogV1* out) {
    static const SY_ForgeTemplateV1 entry{sizeof(SY_ForgeTemplateV1),"pier","Bell at the Pier",build};
    if (abi!=SY_FORGE_ABI_V1 || !out || out->struct_size<sizeof(*out)) return 0;
    *out={sizeof(*out),SY_FORGE_ABI_V1,1,&entry};
    return 1;
}
```

From the installed toolkit root in a Visual Studio x64 developer shell, compile the example, bake it and play through the two interactions.

```powershell
cl.exe /nologo /std:c++20 /EHsc /LD /DSY_BUILD_PLUGIN /I sdk pier.cpp /Fe:pier.dll
.\bin\syforge.exe bake .\pier.dll pier .\PierSource
@("level chapter1","use 5 4","use 11 4","finish") | Set-Content -Encoding ascii .\pier.orders
.\bin\sy.exe game-test .\PierSource\game.sycampaign .\pier.orders
```

## Editor binary contract

| Field or symbol | Contract |
| --- | --- |
| Target | Windows x64, C ABI using `SY_CALL`. Plugins may be written in C or C++20. The extension DLL exports the undecorated `sy_plugin_query` symbol. |
| `sy_plugin_query(abi, output)` | Called once after loading the DLL. The host initializes `output->struct_size` to the writable capacity. Return `SY_UNSUPPORTED_ABI` for an unsupported ABI or insufficient space. Successful v1 queries fill all of `SY_PluginV1`, including `struct_size`, ABI and role. |
| Plugin metadata | `id` is a lowercase ASCII namespace using letters, digits, period, underscore and hyphen, with a maximum of 88 bytes. IDs are unique among active modules. `name` and `version` are nonempty UTF-8 strings of up to 255 and 40 bytes respectively. Metadata pointers stay valid until the DLL unloads. |
| Role | ABI v1 supports `SY_ROLE_EDITOR`. These modules run inside Studio and are excluded from standalone game exports. |
| `start(host)` | Called on the Studio thread. Check the host ABI and structure size. Retain the read-only host table through `stop`, if needed. Register commands here and return `SY_OK` to activate them. On failure, release plugin-owned state before returning. The host discards the candidate registrations. |
| `register_command(context, command)` | Use the context from the supplied host table. The host copies the ID and label during the call. Command ID begins with plugin ID and a period, fits in 88 bytes and is unique. Label is nonempty UTF-8 and up to 86 bytes. The host accepts up to 24 commands per module and 16 modules per Studio session. |
| `run(userdata, invocation)` | Called synchronously on the Studio thread. `userdata` is the exact pointer supplied at registration. Invocation fields are read-only and title storage is valid for the duration of the call. Return `SY_OK` on success. Keep commands responsive and avoid retaining the invocation pointer. |
| `log(context, message)` | Writes one UTF-8 status message up to 255 bytes. The host copies the string. Use it from the Studio thread during start, command execution or stop. |
| `read_cell(context, cell)` | During a command, initialize `SY_CellV1.struct_size`, `x` and `y`. On success the host fills the tile, elevation and flooding-region flag from that command's current draft. Coordinates are zero-based map cells. |
| `apply_cells(context, cells, count)` | During a command, pass 1 to 4096 cell records with exact v1 structure sizes. Tile uses `SY_Tile`; elevation is 0–7 and flooding region is 0 or 1. Send each cell at most once per batch. The engine validates the entire batch against the map before applying it to the command draft. Return `SY_OK` from the command to commit its draft as one undoable editor operation. Other return values roll back the command. |
| `stop()` | Optional. The host calls it once after a successful start, before unloading the DLL. Stop callbacks in flight and free plugin-owned resources before returning. The host owns its registration and output storage. |

The public structs start with a byte-size field. Read a field only when the relevant structure is large enough for the requested ABI. Use POD values and borrowed UTF-8 strings across the boundary. Keep memory allocations, C++ classes and standard library objects within the module that creates them. Catch exceptions inside the module. ABI v1 calls run serially on the Studio thread. The only supported lifetime is from explicit load to Studio shutdown or unload.

### Result values

| Result | Meaning |
| --- | --- |
| `SY_OK` | Operation succeeded |
| `SY_BAD_ARGUMENT` | Invalid metadata, registration or invocation |
| `SY_DUPLICATE_ID` | An active command already uses the ID |
| `SY_INVALID_PHASE` | Registration was attempted outside startup |
| `SY_LIMIT_REACHED` | The module exceeded the registration budget |
| `SY_UNSUPPORTED_ABI` | The requested binary contract is unavailable |
| `SY_FAILED` | The operation failed without a more specific classification |

Native DLLs run with Studio's process rights. Load plugins from sources you trust. ABI negotiation checks compatibility after the operating system loads the code. It provides no isolation. Project and scenario imports never load DLLs.

## Compatibility checks

The SDK fixture builds a DLL outside the Studio target and checks load, negotiation, registration, invocation, a terrain edit, duplicate rejection and unload. Extend the current ABI by introducing a new versioned table and retaining the old entry point contract. Version authored schemas separately from ABI changes.

## Gameplay predicate plugins

Open [interval.syrules](examples/interval.syrules) in the Rule workbench, load `interval_rule.dll` through **Load predicate DLL**, and run the fixture. You can also run the example from the extracted kit root in PowerShell.

```powershell
.\bin\sy.exe rules-plugin-run .\sdk\examples\interval.syrules .\sdk\bin\interval_rule.dll
```

The sample finishes at tick 43. `sample.interval.every 20 3` is true on ticks where the remainder is 3. `sample.interval.gated 2 7 3` is true when signal 2 is on and counter 7 is at least 3. The file combines those native predicates with an ordinary authored action.

| Symbol or field | Contract |
| --- | --- |
| `sy_rule_plugin_query` | Exported C entry point. The host passes ABI v1 and sets the output's writable structure size. Return `SY_RULE_UNSUPPORTED_ABI` if the ABI or size is incompatible. |
| `SY_RulePluginV1` | Declare a module ID, human-readable name and version, then 1 to 24 predicate records. Metadata strings and the table belong to the DLL and remain valid until it unloads. |
| `SY_RulePredicateV1` | Exact v1 record size, a unique predicate ID beginning with the module ID and a dot, exact arity from 0 to 8 and a non-null evaluator. IDs use lowercase ASCII, digits, underscore, hyphen and dot-separated nonempty segments, up to 88 bytes. |
| `SY_RuleViewV1` | Read-only view for one synchronous call. Read the completed tick or query a declared counter or signal by numeric ID. Signals read as 0 or 1. The context and all borrowed arguments expire when the evaluator returns. |
| `SY_RuleEvaluateV1` | Use the typed signed 32-bit arguments and supplied view. On success write exactly 0 for unmet or 1 for met and return `SY_RULE_OK`. Return `SY_RULE_BAD_ARGUMENT`, `SY_RULE_MISSING_INPUT` or `SY_RULE_FAILED` for an error. |

Keep predicates deterministic and side-effect free. Use no wall clock, network, filesystem, random source or hidden mutable state in an evaluator. The rules engine rolls back its own tick on plugin errors. Native loading assumes trusted code and cannot enforce purity or undo a DLL's side effects.

To ship predicates, include the DLL in **Campaign designer → Gameplay plugins**, then link the rules program to a mission. The exporter copies declared DLLs into the release, and the player resolves them from the relocated manifest. Editor DLLs have a separate role. A shipped rule can decide which mission comes next or change traversal in a bound region. See the [campaign guide](../Campaign.md) for authoring and deployment.
