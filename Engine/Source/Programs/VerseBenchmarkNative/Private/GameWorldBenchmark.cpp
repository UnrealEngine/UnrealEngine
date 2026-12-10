// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// A small game-world simulation used to benchmark closed-mode native code called from Verse.
//
// Entities are addressed by sparse handles through a TMap (as gameplay code addresses actors), and
// each update touches several fields of an entity that lives in persistent native memory. This is
// the shape of typical gameplay natives: a handful of field writes per call, behind a lookup.

#include "AutoRTFM.h"
#include "BenchmarkCommon.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "VerseBenchmarkNative.gen.h"

namespace verse
{
namespace GameWorldBench
{
using BenchmarkCommon::FChecksum;
using BenchmarkCommon::FRandom;

// World is WorldExtent x WorldExtent units in 1/256 fixed point.
constexpr int32 WorldExtent = 4096 << 8;
constexpr int32 HistoryLength = 8;
constexpr int32 KillFeedLength = 64;

enum EEntityFlags : uint32
{
	EF_Alive = 1u << 0,
	EF_InCombat = 1u << 1,
	EF_ShieldBroken = 1u << 2,
	EF_LowHealth = 1u << 3,
};

struct FEntity
{
	int32 Handle;
	int32 Team;
	int32 X;
	int32 Y;
	int32 VX;
	int32 VY;
	int32 Health;
	int32 MaxHealth;
	int32 Shield;
	int32 MaxShield;
	int32 Armor;
	int32 Cooldown;
	int32 CombatTimer;
	int32 RespawnTimer;
	uint32 Flags;
	int32 Kills;
	int32 Deaths;
	int64 DamageDealt;
	int64 DamageTaken;
	int32 History[HistoryLength];
	int32 HistoryHead;
};

struct FKillEvent
{
	int32 Killer;
	int32 Victim;
	int64 Tick;
};

struct FGameWorld
{
	TArray<FEntity> Entities;
	TMap<int32, int32> HandleToIndex;
	TArray<FKillEvent> KillFeed;
	int32 KillFeedHead = 0;
	int64 Tick = 0;
	int64 TotalKills = 0;
	FRandom Random;
};

FGameWorld GWorld;

void SpawnEntity(FEntity& Entity, FRandom& Random)
{
	Entity.X = Random.Range(WorldExtent);
	Entity.Y = Random.Range(WorldExtent);
	Entity.VX = Random.Between(-512, 512);
	Entity.VY = Random.Between(-512, 512);
	Entity.Health = Entity.MaxHealth;
	Entity.Shield = Entity.MaxShield;
	Entity.Cooldown = 0;
	Entity.CombatTimer = 0;
	Entity.RespawnTimer = 0;
	Entity.Flags = EF_Alive;
}

// Kept out of line, like a per-actor Tick: one call, many field writes.
FORCENOINLINE void TickEntity(FEntity& Entity, FRandom& Random)
{
	if (!(Entity.Flags & EF_Alive))
	{
		if (--Entity.RespawnTimer <= 0)
		{
			SpawnEntity(Entity, Random);
		}
		return;
	}

	Entity.X += Entity.VX;
	Entity.Y += Entity.VY;
	if (Entity.X < 0 || Entity.X >= WorldExtent)
	{
		Entity.VX = -Entity.VX;
		Entity.X = FMath::Clamp(Entity.X, 0, WorldExtent - 1);
	}
	if (Entity.Y < 0 || Entity.Y >= WorldExtent)
	{
		Entity.VY = -Entity.VY;
		Entity.Y = FMath::Clamp(Entity.Y, 0, WorldExtent - 1);
	}

	if (Entity.Cooldown > 0)
	{
		--Entity.Cooldown;
	}

	if (Entity.CombatTimer > 0)
	{
		--Entity.CombatTimer;
	}
	else
	{
		Entity.Flags &= ~EF_InCombat;
		if (Entity.Shield < Entity.MaxShield)
		{
			Entity.Shield = FMath::Min(Entity.Shield + 3, Entity.MaxShield);
			if (Entity.Shield == Entity.MaxShield)
			{
				Entity.Flags &= ~EF_ShieldBroken;
			}
		}
		if (Entity.Health < Entity.MaxHealth)
		{
			++Entity.Health;
		}
	}

	if (Entity.Health * 4 < Entity.MaxHealth)
	{
		Entity.Flags |= EF_LowHealth;
	}
	else
	{
		Entity.Flags &= ~EF_LowHealth;
	}
}

// Kept out of line, like a damage-handling component method.
FORCENOINLINE int32 ApplyDamageToEntity(FGameWorld& World, FEntity& Attacker, FEntity& Target, int32 Amount)
{
	if (!(Target.Flags & EF_Alive) || !(Attacker.Flags & EF_Alive))
	{
		return Target.Health;
	}

	// Armor reduces damage by Armor percent, then shields absorb before health.
	int32 Damage = FMath::Max(1, Amount - (Amount * Target.Armor) / 100);
	if (Attacker.Team == Target.Team)
	{
		Damage /= 4;
	}

	Attacker.Cooldown = 3;
	Attacker.CombatTimer = 30;
	Attacker.Flags |= EF_InCombat;
	Attacker.DamageDealt += Damage;

	Target.CombatTimer = 30;
	Target.Flags |= EF_InCombat;
	Target.DamageTaken += Damage;
	Target.History[Target.HistoryHead] = Damage;
	Target.HistoryHead = (Target.HistoryHead + 1) % HistoryLength;

	if (Target.Shield > 0)
	{
		const int32 Absorbed = FMath::Min(Target.Shield, Damage);
		Target.Shield -= Absorbed;
		Damage -= Absorbed;
		if (Target.Shield == 0)
		{
			Target.Flags |= EF_ShieldBroken;
		}
	}

	Target.Health -= Damage;
	if (Target.Health <= 0)
	{
		Target.Health = 0;
		Target.Flags &= ~(EF_Alive | EF_InCombat);
		Target.RespawnTimer = 20;
		++Target.Deaths;
		++Attacker.Kills;
		++World.TotalKills;

		FKillEvent Event{Attacker.Handle, Target.Handle, World.Tick};
		if (World.KillFeed.Num() < KillFeedLength)
		{
			World.KillFeed.Add(Event);
		}
		else
		{
			World.KillFeed[World.KillFeedHead] = Event;
			World.KillFeedHead = (World.KillFeedHead + 1) % KillFeedLength;
		}
	}
	return Target.Health;
}
} // namespace GameWorldBench

using namespace GameWorldBench;

TOptional<EVerseTrue> Benchmarks::BenchRequireClosed()
{
#if UE_AUTORTFM
	if (!AutoRTFM::IsClosed())
	{
		return {};
	}
#endif
	return EVerseTrue::Value;
}

TOptional<EVerseTrue> Benchmarks::BenchNativeWritesRollBack()
{
#if UE_AUTORTFM
	return EVerseTrue::Value;
#else
	return {};
#endif
}

void Benchmarks::BenchWorldReset(int64 Seed, int64 EntityCount)
{
	FGameWorld& World = GWorld;
	const int32 Count = static_cast<int32>(FMath::Clamp<int64>(EntityCount, 1, 1 << 20));

	World.Entities.Reset();
	World.HandleToIndex.Reset();
	World.KillFeed.Reset();
	World.KillFeedHead = 0;
	World.Tick = 0;
	World.TotalKills = 0;
	World.Random.Seed(Seed);

	World.Entities.SetNumZeroed(Count);
	World.HandleToIndex.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FEntity& Entity = World.Entities[Index];
		Entity.Handle = Index * 7919 + 13;
		Entity.Team = World.Random.Range(4);
		Entity.MaxHealth = World.Random.Between(80, 160);
		Entity.MaxShield = World.Random.Between(0, 100);
		Entity.Armor = World.Random.Between(0, 40);
		SpawnEntity(Entity, World.Random);
		World.HandleToIndex.Add(Entity.Handle, Index);
	}
}

TArray<int64> Benchmarks::BenchWorldEntityIds()
{
	TArray<int64> Result;
	Result.Reserve(GWorld.Entities.Num());
	for (const FEntity& Entity : GWorld.Entities)
	{
		Result.Add(Entity.Handle);
	}
	return Result;
}

void Benchmarks::BenchWorldTick(int64 Ticks)
{
	FGameWorld& World = GWorld;
	for (int64 Step = 0; Step < Ticks; ++Step)
	{
		++World.Tick;
		for (FEntity& Entity : World.Entities)
		{
			TickEntity(Entity, World.Random);
		}
	}
}

int64 Benchmarks::BenchApplyDamage(int64 Attacker, int64 Target, int64 Amount)
{
	FGameWorld& World = GWorld;
	const int32* AttackerIndex = World.HandleToIndex.Find(static_cast<int32>(Attacker));
	const int32* TargetIndex = World.HandleToIndex.Find(static_cast<int32>(Target));
	if (!AttackerIndex || !TargetIndex || *AttackerIndex == *TargetIndex)
	{
		return -1;
	}
	return ApplyDamageToEntity(
		World,
		World.Entities[*AttackerIndex],
		World.Entities[*TargetIndex],
		static_cast<int32>(FMath::Clamp<int64>(Amount, 0, 1000)));
}

int64 Benchmarks::BenchWorldChecksum()
{
	const FGameWorld& World = GWorld;
	FChecksum Checksum;
	Checksum.Add(World.Tick);
	Checksum.Add(World.TotalKills);
	for (const FEntity& Entity : World.Entities)
	{
		Checksum.Add(Entity.X);
		Checksum.Add(Entity.Y);
		Checksum.Add(Entity.VX);
		Checksum.Add(Entity.VY);
		Checksum.Add(Entity.Health);
		Checksum.Add(Entity.Shield);
		Checksum.Add(Entity.Cooldown);
		Checksum.Add(Entity.CombatTimer);
		Checksum.Add(Entity.RespawnTimer);
		Checksum.Add(Entity.Flags);
		Checksum.Add(Entity.Kills);
		Checksum.Add(Entity.Deaths);
		Checksum.Add(Entity.DamageDealt);
		Checksum.Add(Entity.DamageTaken);
		Checksum.Add(Entity.HistoryHead);
		for (int32 Damage : Entity.History)
		{
			Checksum.Add(Damage);
		}
	}
	for (const FKillEvent& Event : World.KillFeed)
	{
		Checksum.Add(Event.Killer);
		Checksum.Add(Event.Victim);
		Checksum.Add(Event.Tick);
	}
	return Checksum.Get();
}
} // namespace verse
