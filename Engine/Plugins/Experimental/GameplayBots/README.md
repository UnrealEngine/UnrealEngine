# Gameplay Bots (V0.1, experimental)

Game-agnostic bots for any Unreal game. A bot is any controller with a `UBotComponent`: an AI controller the plugin spawns, or an existing
controller it adopts (an NPC, or the host's own player for tests). Bots run on the server or in a standalone game; clients load nothing.

## Pieces

| Piece | What it is | Who writes it |
|---|---|---|
| `UBotConfiguration` (data asset) | Bot setup for one game context (game mode, arena actor): behaviors, game adapter, `bManualDrive` | Designers |
| `UBotBehavior` | One thing a bot does (Move To, Engage, ...). Highest-priority startable behavior runs | Programmers, Blueprint |
| `UBotService` | Runs alongside a behavior (shoot while running to the flag) | Programmers, Blueprint |
| `UBotDecisionPolicy` | Orders the startable behaviors when a bot picks one. Default: by priority | Optional: programmers, Blueprint |
| `UBotGameAdapter` | How bots join, team up, spawn and die in this game; lists the game's features and context refresh triggers | One per game |
| `UBotFeature` | A capability: Movement, Combat. The game subclasses it for its own rules (how to fire, who is hostile) | One per game and feature |

Modules: `GameplayBots` (core), `GameplayBotsMovement` (navmesh moves, stuck recovery, runtime navmesh), `GameplayBotsCombat` (aim, fire, hostility),
`GameplayBotsToolset` (Unreal MCP tools, editor only).

## Set up a game
Without any setup, bots already spawn, join, move on the navmesh, jump and aim (the default adapter carries a Movement and a Combat feature);
firing and hostility need your game's combat feature. For more:
1. Subclass `UBotGameAdapter` (Blueprint is fine): override `JoinTeam`, `GetTeam`, `SpawnPawnForBot`, `IsAlive` as your game needs.
   Add the features your game has to `Features`, e.g. Movement and your subclass of Combat (override `StartFire`, `StopFire`, `AreHostile`;
   set `RefireIntervalSeconds` when weapons fire once per press). Optionally override `GiveItem` / `GetItemNames` for test tools.
2. Create a `UBotConfiguration` per game context: `ContextClass` (your game mode or arena class), `Behaviors`, and the adapter.
   Anywhere under `/Game`: the plugin registers the `BotConfiguration` primary asset type there (`Config/DefaultGame.ini`), so configurations are
   found and cooked without being referenced. Configurations elsewhere need their own `PrimaryAssetTypesToScan` entry in the game's `DefaultGame.ini`.
   A configuration with an adapter and no `ContextClass` never matches; it only supplies the adapter when no matching configuration has one.
3. Spawn bots: Unreal MCP `EnsureTeams` / `SpawnBots`, console `GameplayBots.Spawn`, or `UBotsSubsystem::SpawnBots` from code.

## Contexts
A bot re-checks its context every `ContextRefreshIntervalSeconds` of the adapter (default 1 s; console `GameplayBots.ContextRefreshInterval`
overrides it, 0 = never poll). A different configuration interrupts the running behavior; a different context of the same configuration
(another arena of the same class) only updates `GetContext`, and the behavior ends by its own rules. For game events the bots can't see
(a round started, a door opened the arena), add a `UBotContextRefreshTrigger` to the adapter's `ContextRefreshTriggers` (Levels Changed is
built in; subclass for your events) or call `UBotsSubsystem::RefreshAllContexts` / `UBotComponent::RefreshContext`.

## Write a behavior
Subclass `UBotBehavior` and override `CanStart`, `StartBehavior`, `TickBehavior` (return Running / Succeeded / Failed) and `EndBehavior` (always called once: clean up there).
Get features with `Bot->FindFeature<UBotMovementFeature>()` (Blueprint: `Get Feature`). In C++, add the features you need in the constructor:

```cpp
UMyBehavior::UMyBehavior()
{
	RequiredFeatures.Add(UBotMovementFeature::StaticClass());
}
```

The behavior then never starts in a game without that feature, and a configuration whose adapter lacks it fails validation when saved. Everything a behavior started (moves, fire, aim)
stops when it ends.

## Let a model pick behaviors
By default a bot runs the highest-priority behavior that can start (`UBotDecisionPolicy_Priority`). For smarter opponents, subclass
`UBotDecisionPolicy` (C++ or Blueprint) and set it as the configuration's `DecisionPolicy`: `OrderBehaviors` gets the behaviors that are ready,
have their features and pass their conditions, and returns them in the order to try. Score them, plan, or ask a local or remote language model;
the bot's recent results and feature state are on the `UBotComponent`. Behaviors and features stay as they are. Each bot runs its own copy of the
policy, so it can keep per-bot state. Planned for V1: an asynchronous slot for decision makers slower than a tick.

## Drive bots from tools and tests (manual drive)
A bot in manual drive runs no behaviors and waits for commands. Any drive command switches it on; `SetManualDrive(Bot, false)` hands it back.
The MCP tools load in the editor only (Play In Editor), not under `-game`. At most 100 bots per spawn call.

| MCP tool | Does |
|---|---|
| `GetStatus` | Teams, navigation, one line per bot: index, location, behavior or `drive=manual`, `move=to/arrived/stopped`, `moveFailed`, aim, firing |
| `EnsureTeams`, `SpawnBots(Count, Team, bManualDrive)`, `RemoveBots` | Add and remove bots |
| `MoveBotTo(Bot, Location)` | Walk there on the navmesh, recovering when stuck |
| `SetBotMoveInput(Bot, Direction, Seconds)` | Hold a direction, no navmesh needed |
| `BotJump`, `AimBotAt(Bot, Location)`, `SetBotFiring(Bot, bFire)`, `FireBotShots(Bot, Shots)`, `StopBot` | Act |
| `GiveBotItem(Bot, Item)` | Give an item by the game's name (the adapter's `GiveItem`; an unknown name lists `GetItemNames`) |
| `AdoptPlayer(PlayerIndex)`, `ReleasePlayer(Bot)` | Take over the host's own player and give it back |

Same from code: `UBotComponent::SetManualDrive`, then the feature functions (`MoveToLocation`, `SetMoveInput`, `Jump`, `SetAimLocation`, `StartFiring`).

## Limits in V0.1
- The game owns deaths and respawns: the framework never respawns a bot. Give the adapter a `BotControllerClass` that takes part in your
  respawn flow the way your player controller does. Spawned bots skip the game's login (`PostLogin`): set them up in the adapter's `ConfigureBot`.
  A bot that gets no first pawn (nothing to spawn at yet) asks `SpawnPawnForBot` again three times, 2 s apart, then logs an error and waits.
- Remote clients' players can't be driven (the server can't move a pawn its client controls). Server bots and the host's player can.
- Navigation: bots path on the navmesh (the plugin can build one at runtime). Without one, `bMoveStraightWithoutNavmesh` walks straight at the goal.
  Planned for V1: a lightweight mode on top of that, steering around obstacles with a few raycasts, for many cheap bots that must not load the
  server with navmesh queries.
- Not yet: Verse API, framework tests, optional modules (input, abilities, debug), asynchronous decision policies. Planned for V1.

## Console
`-BotConfig=<asset path>` (non-shipping) forces that configuration on every bot, whether or not its context matches; the bot's context is then
null unless it does. A path that doesn't load is an error and bots get no configuration.
`GameplayBots.Spawn`, `GameplayBots.EnsureTeams`, `GameplayBots.Remove`, `GameplayBots.Status`, `GameplayBots.Nav.Status`, `GameplayBots.Nav.Update`, `GameplayBots.Nav.Rebuild`; cvars `GameplayBots.AutoSpawnCount`, `GameplayBots.ContextRefreshInterval`, `GameplayBots.Nav.Runtime`, `GameplayBots.Nav.Lock`.
