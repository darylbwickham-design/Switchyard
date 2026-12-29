# Lessons from the isometric era

[Overview](README.md) · [Architecture](Architecture.md) · [Creator guide](Game-Studio.md)

How do you keep a crowd of tiny units readable, move a squad through a narrow crossing and let a designer tune a mission quickly? The people who built *Tiberian Sun*, *Red Alert 2* and *MechCommander* described different parts of that problem. Their accounts inform Switchyard’s design. The engine, games and examples here are original work.

## Westwood and the three-quarter view

Westwood’s *Tiberian Sun* postmortem describes choosing a three-quarter view and balancing visual detail against the cost of drawing hundreds of actors. The team also emphasized mission design and playtesting, and recommended bringing network play into development early enough to influence balance. [Westwood’s postmortem](https://www.gamedeveloper.com/design/postmortem-westwood-studios-command-and-conquer-tiberian-sun)

Harvard Bonin recalls that the *Red Alert 2* team used the *Tiberian Sun* engine. [Interview with Harvard Bonin](https://devtodevpodcast.beehiiv.com/p/dev-to-dev-s03-e07-harvard-bonin)

The contrast between the subdued *Tiberian Sun* landscapes and the brighter *Red Alert 2* palette suggests a useful design choice. Keep the projection consistent and give each game control of its art direction. Westwood artist Eric Gooch’s archive shows how vehicles, walkers and buildings relate at different scales. [Eric Gooch’s production archive](https://www.cybergooch.com/pages/tibsunarchive/tsa_main.htm)

### Why a route can still produce a bad move

Louis Castle describes the complications of moving groups over changing terrain. A route can pass through a choke point while friendly units block one another at its entrance. Castle discusses separating the route search from local traffic decisions and trying alternatives when movement stalls. [Louis Castle on Tiberian Sun pathfinding](https://arstechnica.com/video/watch/war-stories-c-and-c-tiberian-sun/)

That distinction matters when debugging a playtest. If several units seem to jump to a destination, check where each was ordered, which cells it actually visited and which positions appeared on screen. Those are three separate observations.

These accounts are the basis for the Westwood discussion. EA’s source release list covers *Tiberian Dawn*, the original *Red Alert*, *Renegade* and *Generals*. It omits *Tiberian Sun* and *Red Alert 2*. [EA’s release list](https://www.ea.com/games/command-and-conquer/news/modding-faq)

## FASA and the two MechCommander games

Engineer Andy Glaister describes optimizing the original *MechCommander* in 256-color mode with assembly and working with technical director Frank Savage on graphics routines and effects. For the sequel, Glaister identifies **GameOS** as the underlying engine and credits Savage with substantial custom work. GameOS provided shared math, audio, UI, 3D, profiling and debugging tools across titles. [Andy Glaister’s engineering history](https://www.glaister.com/History/Andy/Andy%20History.htm)

The documentation for Microsoft’s 2006 *MechCommander 2* Shared Source release describes how the build handled assets and dependencies. It also identifies missing pieces, including original networking components. This makes the release useful for studying the sequel’s toolchain, with clear limits on what can be learned about multiplayer. [Release readme](https://github.com/SimonDarksideJ/MechCommander2-Source) · [Archived Microsoft download listing](https://legacyupdate.net/download-center/download/11457/microsoft-mechcommander-2-shared-source-release)

## How Switchyard applies these lessons

| Design question | What to inspect in Switchyard |
| --- | --- |
| Can two games share a camera and still look different? | Compare [terrain surfaces](Landscape.md) and [unit art](Arsenal.md) at normal play scale. Check that silhouettes stand out against the ground. |
| What happens when a squad turns a corner? | Follow an order from [group planning](src/group_orders.cpp) to [simulation](src/rts.cpp) and [travel samples](src/rts_travel.hpp). The [travel tests](tests/travel_tests.cpp) cover the display step. |
| Can the same tools make different kinds of games? | Open the mixed campaign in [Game Studio](Game-Studio.md). The campaign links chapters while each level selects its own simulation. |
| Can a designer repeat a playtest? | The [sample orders](proof/5.orders) exercise a complete game. The [architecture walkthrough](Architecture.md) shows how to run one and export it. |
| Can a networked match reveal a simulation mismatch? | The [RTS duel implementation](src/duel.cpp) checks state across peers. The [duel tests](tests/duel_tests.cpp) exercise the network path. |
| Which extensions must ship with a game? | The [plugin SDK](sdk/README.md) separates editor commands and offline generators from the gameplay predicates a player loads. |

One graphics experiment runs independently of the desktop renderer. The [Direct3D 11 compositor test](tests/sprite_gpu_tests.cpp) uploads sprites, checks depth ordering, alpha blending and point sampling, then reads pixels back without opening a game window. Microsoft’s WARP software rasterizer lets the test run without a hardware graphics device. The interactive desktop uses its own CPU renderer. [Microsoft’s WARP guide](https://learn.microsoft.com/windows/win32/direct3darticles/directx-warp)
