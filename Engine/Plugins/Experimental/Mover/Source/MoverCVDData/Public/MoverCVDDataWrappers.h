// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataWrappers/ChaosVDDataSerializationMacros.h"
#include "DataWrappers/ChaosVDParticleDataWrapper.h"
#include "UObject/ObjectMacros.h"

#include "MoverCVDDataWrappers.generated.h"

USTRUCT(DisplayName="Mover Particle Info")
struct FMoverCVDSimDataParticleInfo
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category="Mover Info")
	int32 SolverID = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, Category="Mover Info")
	int32 ParticleID = INDEX_NONE;
};

USTRUCT(DisplayName="Mover Sim Data")
struct FMoverCVDSimDataWrapper : public FChaosVDWrapperDataBase
{
	GENERATED_BODY()
	
	inline static FStringView WrapperTypeName = TEXT("FMoverCVDSimDataWrapper");

	int32 SolverID = INDEX_NONE;
	int32 ParticleID = INDEX_NONE;
	TArray<uint8> SyncStateBytes;
	TArray<uint8> InputCmdBytes;
	TArray<uint8> InputMoverDataCollectionBytes;

	MOVERCVDDATA_API bool Serialize(FArchive& Ar);
};

CVD_IMPLEMENT_SERIALIZER(FMoverCVDSimDataWrapper)

USTRUCT()
struct FMoverCVDSimDataContainer
{
	GENERATED_BODY()

	TMap<int32, TArray<TSharedPtr<FMoverCVDSimDataWrapper>>> SimDataBySolverID;
};