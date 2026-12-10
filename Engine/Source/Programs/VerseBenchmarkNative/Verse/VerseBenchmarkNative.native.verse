# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

# Runs the native C++ implementation of the n-body benchmark using the supplied flattened body data.
RunNBodyBenchmark<public><native>(
    InitialBodies:[]float,
    BodyCount:int,
    BodyFieldCount:int,
    MaxN:int,
    MaxMultiple:int
)<transacts><decides>:float

# Calculates one n-body interaction in C++, then calls back into Verse to transactionally update both bodies.
AdvanceNBodyPair<public><native>(
    UpdateI(VX:float, VY:float, VZ:float)<transacts>:void,
    UpdateJ(VX:float, VY:float, VZ:float)<transacts>:void,
    IX:float, IY:float, IZ:float, IVX:float, IVY:float, IVZ:float, IMass:float,
    JX:float, JY:float, JZ:float, JVX:float, JVY:float, JVZ:float, JMass:float,
    DT:float
)<transacts>:void

# ---------------------------------------------------------------------------------------------
# Closed-mode native workloads.
#
# Each of these natives mutates C++ state that lives outside the transaction (it is owned by the
# native module, much like engine state owned by actors and components). When called from Verse
# the natives run in AutoRTFM's closed mode, so every write is recorded and can be rolled back.
# All state is fixed-point integer so checksums are deterministic on every platform.
# ---------------------------------------------------------------------------------------------

# Fails unless the calling native code is running in AutoRTFM's closed mode. Drivers call this
# once per run so that a benchmark cannot silently stop measuring closed-mode code. Always succeeds
# in builds without AutoRTFM (such as VerseCLRNoAutoRTFM), where natives cannot run in the closed.
BenchRequireClosed<public><native>()<transacts><decides>:void

# Succeeds if writes made by natives are rolled back when a transaction fails, which requires
# AutoRTFM. Fails in builds without AutoRTFM.
BenchNativeWritesRollBack<public><native>()<transacts><decides>:void

# --- Game world: entities with health, shields, movement, cooldowns and a kill feed. ---

# Rebuilds the world with EntityCount entities. Entity handles are sparse (not indices).
BenchWorldReset<public><native>(Seed:int, EntityCount:int)<transacts>:void

# Returns the entity handles in creation order.
BenchWorldEntityIds<public><native>()<transacts>:[]int

# Advances every entity by Ticks simulation steps (movement, regeneration, timers, respawns).
BenchWorldTick<public><native>(Ticks:int)<transacts>:void

# Applies one damage event from Attacker to Target. Returns the target's remaining health.
BenchApplyDamage<public><native>(Attacker:int, Target:int, Amount:int)<transacts>:int

# Order-dependent hash of all world state.
BenchWorldChecksum<public><native>()<transacts>:int

# --- Inventory: per-player item maps, slot arrays, crafting, sorting and string event logs. ---

BenchInventoryReset<public><native>(Seed:int, PlayerCount:int)<transacts>:void

# Performs OpCount pseudo-random inventory operations for one player.
BenchInventoryTurn<public><native>(Player:int, OpCount:int)<transacts>:void

BenchInventoryChecksum<public><native>()<transacts>:int

# --- Crowd: uniform-grid neighbour queries and steering over persistent scratch arrays. ---

BenchCrowdReset<public><native>(Seed:int, AgentCount:int)<transacts>:void

BenchCrowdStep<public><native>(Steps:int)<transacts>:void

BenchCrowdChecksum<public><native>()<transacts>:int

# --- Pathfinding: A* over a grid with a binary heap and generation-stamped node scratch. ---

BenchPathReset<public><native>(Seed:int, GridSize:int)<transacts>:void

# Runs QueryCount path queries. Returns the sum of path costs (unreachable queries count -1).
BenchPathQueries<public><native>(QueryCount:int)<transacts>:int
