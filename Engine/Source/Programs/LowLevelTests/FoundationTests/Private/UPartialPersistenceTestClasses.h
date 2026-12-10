// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/UObjectPartials.h"
#include "UPartialPersistenceTestClasses.generated.h"

// ============================================================================
// SaveGame and Config data keyed by property name
// ============================================================================

// Owner of FPersistencePartial. The tests read and write config through a temporary config cache, never GConfig or disk
UCLASS(Partial, Config = Engine)
class UPersistencePartialObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(SaveGame)
	int32 OwnerSaveGameValue = 1;

	UPROPERTY(Config)
	int32 OwnerConfigValue = 2;
};

// UPersistencePartialObject before its properties moved into FPersistencePartial: the same names, all declared on the class.
// Data saved from it stands in for player data (SaveGame records, level saves, settings) saved by a build before the move
UCLASS(Config = Engine)
class UPersistenceNativeObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(SaveGame)
	int32 OwnerSaveGameValue = 1;

	UPROPERTY(Config)
	int32 OwnerConfigValue = 2;

	UPROPERTY(SaveGame)
	int32 SaveGameValue = 10;

	UPROPERTY(SaveGame)
	FString SaveGameString = TEXT("SaveGameDefault");

	UPROPERTY(SaveGame)
	TArray<int32> SaveGameArray;

	UPROPERTY(SaveGame)
	uint8 bSaveGameFlag : 1;

	UPROPERTY()
	int32 NotSaveGameValue = 20;

	// Renamed to SaveGameValueRenamed when it moved into FPersistencePartial
	UPROPERTY(SaveGame)
	int32 SaveGameValueBeforeRename = 30;

	UPROPERTY(Config)
	int32 ConfigValue = 40;

	UPROPERTY(Config)
	FString ConfigString = TEXT("ConfigDefault");

	UPROPERTY(Config)
	TArray<int32> ConfigArray;
};

// ============================================================================
// Class layout, which cooked (unversioned) data depends on
// ============================================================================

// Layout before the split: Moved sits between two properties that stay on the class
UCLASS()
class ULayoutNativeObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	int32 First = 1;

	UPROPERTY()
	int32 Moved = 2;

	UPROPERTY()
	int32 Last = 3;
};

// Layout after Moved went into FLayoutMovedPartial
UCLASS(Partial)
class ULayoutPartialObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	int32 First = 1;

	UPROPERTY()
	int32 Last = 3;
};

// ============================================================================
// Anti-cheat field shuffling (UE_OBFUSCATION_SHUFFLE_FIELD) on plain fields of a partial
// ============================================================================

UCLASS(Partial)
class UShuffledFieldsObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	int32 OwnerValue = 5;
};

// ============================================================================
// Server RPCs with struct parameters, like the cosmetic loadout RPCs
// ============================================================================

// Loadout-like payload passed by const reference
USTRUCT()
struct FPartialTestLoadout
{
	GENERATED_BODY()

	UPROPERTY()
	FName CharacterId;

	UPROPERTY()
	TArray<FName> ItemIds;

	UPROPERTY()
	int32 VariantIndex = 0;

	bool operator==(const FPartialTestLoadout& Other) const
	{
		return CharacterId == Other.CharacterId && ItemIds == Other.ItemIds && VariantIndex == Other.VariantIndex;
	}
};

// Shared by the class and partial versions of ServerSetLoadout: rejects what a cheating client could send
inline bool IsValidPartialTestLoadout(const FPartialTestLoadout& Loadout)
{
	return !Loadout.CharacterId.IsNone() && Loadout.ItemIds.Num() <= 4 && Loadout.VariantIndex >= 0;
}

// The loadout RPC before it moved into FLoadoutRpcPartial
UCLASS()
class ULoadoutRpcNativeObject : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	FPartialTestLoadout AppliedLoadout;

	UFUNCTION(Server, Reliable, WithValidation)
	void ServerSetLoadout(const FPartialTestLoadout& Loadout);
	void ServerSetLoadout_Implementation(const FPartialTestLoadout& Loadout) { AppliedLoadout = Loadout; }
	bool ServerSetLoadout_Validate(const FPartialTestLoadout& Loadout) { return IsValidPartialTestLoadout(Loadout); }
};

// Owner of FLoadoutRpcPartial
UCLASS(Partial)
class ULoadoutRpcPartialObject : public UObject
{
	GENERATED_BODY()
};
