// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UPartialPersistenceTestClasses.h"
#include "UPartialPersistenceTestPartials.generated.h"

// Fortnite defines this in its UAC headers, and the anti-cheat build step rewrites the fields it tags. Without that step it compiles away
#ifndef UE_OBFUSCATION_SHUFFLE_FIELD
#define UE_OBFUSCATION_SHUFFLE_FIELD(GroupName)
#endif

// SaveGame and Config properties moved out of UPersistenceNativeObject's layout
UPARTIAL(UPersistencePartialObject)
struct FPersistencePartial
{
	GENERATED_BODY()

	FPersistencePartial()
		: bSaveGameFlag(false)
	{
	}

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

	// Was SaveGameValueBeforeRename on UPersistenceNativeObject
	UPROPERTY(SaveGame)
	int32 SaveGameValueRenamed = 30;

	UPROPERTY(Config)
	int32 ConfigValue = 40;

	UPROPERTY(Config)
	FString ConfigString = TEXT("ConfigDefault");

	UPROPERTY(Config)
	TArray<int32> ConfigArray;
};

UPARTIAL(ULayoutPartialObject)
struct FLayoutMovedPartial
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Moved = 2;
};

// Plain fields tagged for the shuffle, with reflected properties between them, in the order they're declared
UPARTIAL(UShuffledFieldsObject)
struct FShuffleDeclaredPartial
{
	GENERATED_BODY()

	UPROPERTY()
	int32 DeclaredInt = 101;

	uint8 DeclaredByte = 0x11; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleDeclaredPartial.public");

	UPROPERTY()
	FString DeclaredString = TEXT("Declared");

	double DeclaredDouble = 1.5; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleDeclaredPartial.public");

	UPROPERTY()
	uint16 DeclaredShort = 7;

	uint8 bDeclaredBitA : 1 = true; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleDeclaredPartial.public.bitfield");
	uint8 bDeclaredBitB : 1 = false; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleDeclaredPartial.public.bitfield");

	UPROPERTY()
	int64 DeclaredInt64 = 1234567890123;

	int32 GetDeclaredPrivate() const { return DeclaredPrivate; }
	void SetDeclaredPrivate(int32 Value) { DeclaredPrivate = Value; }

private:
	int32 DeclaredPrivate = 9; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleDeclaredPartial.private");
};

// The same members as FShuffleDeclaredPartial after a shuffle moved the plain fields. The shuffle leaves reflected properties where they are
UPARTIAL(UShuffledFieldsObject)
struct FShuffleReorderedPartial
{
	GENERATED_BODY()

	int32 GetReorderedPrivate() const { return ReorderedPrivate; }
	void SetReorderedPrivate(int32 Value) { ReorderedPrivate = Value; }

	uint8 bReorderedBitB : 1 = false; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleReorderedPartial.public.bitfield");

	UPROPERTY()
	int32 ReorderedInt = 101;

	double ReorderedDouble = 1.5; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleReorderedPartial.public");
	uint8 bReorderedBitA : 1 = true; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleReorderedPartial.public.bitfield");

	UPROPERTY()
	FString ReorderedString = TEXT("Reordered");

	UPROPERTY()
	uint16 ReorderedShort = 7;

#if WITH_SERVER_CODE
	// Server-only plain state, like the network protection and tournament members of AFortGameModeAthena
	int32 ReorderedServerOnly = 77; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleReorderedPartial.public");
#endif

	UPROPERTY()
	int64 ReorderedInt64 = 1234567890123;

	uint8 ReorderedByte = 0x11; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleReorderedPartial.public");

private:
	int32 ReorderedPrivate = 9; UE_OBFUSCATION_SHUFFLE_FIELD("FShuffleReorderedPartial.private");
};

// ServerSetLoadout moved out of ULoadoutRpcNativeObject
UPARTIAL(ULoadoutRpcPartialObject)
struct FLoadoutRpcPartial
{
	GENERATED_BODY()

	UPROPERTY()
	FPartialTestLoadout AppliedLoadout;

	UFUNCTION(Server, Reliable, WithValidation)
	void ServerSetLoadout(const FPartialTestLoadout& Loadout);
	void ServerSetLoadout_Implementation(const FPartialTestLoadout& Loadout) { AppliedLoadout = Loadout; }
	bool ServerSetLoadout_Validate(const FPartialTestLoadout& Loadout) { return IsValidPartialTestLoadout(Loadout); }
};
