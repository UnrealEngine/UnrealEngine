// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "SampleTrackArchive.generated.h"

USTRUCT()
struct CONTROLRIG_API FSampleTrackMemoryData
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	TArray<uint8> Buffer;

	UPROPERTY()
	TArray<FName> Names;

	UPROPERTY()
	TArray<FString> ObjectPaths;
	
	void Serialize(FArchive& Ar);
	friend FArchive& operator<<(FArchive& Ar, FSampleTrackMemoryData& P)
	{
		P.Serialize(Ar);
		return Ar;
	}
};

class CONTROLRIG_API FSampleTrackMemoryWriter : public FMemoryWriter
{
public:
	FSampleTrackMemoryWriter() = delete;
	FSampleTrackMemoryWriter(FSampleTrackMemoryData& InOutData, bool bIsPersistent = false);
	
	using FMemoryWriter::operator<<; // For visibility of the overloads we don't override

	virtual FArchive& operator<<(FName& Value) override;
	virtual FArchive& operator<<(FText& Value) override;
	virtual FArchive& operator<<(class UObject*& Value) override;
	virtual FArchive& operator<<(struct FObjectPtr& Value) override;

protected:
	FSampleTrackMemoryData& Data;
	TMap<FName,int32> NameToIndex;
	TMap<UObject*, int32> ObjectToIndex;
};

class CONTROLRIG_API FSampleTrackMemoryReader : public FMemoryReader
{
public:
	FSampleTrackMemoryReader() = delete;
	FSampleTrackMemoryReader(FSampleTrackMemoryData& InOutData, bool bIsPersistent = false);
	
	using FMemoryReader::operator<<; // For visibility of the overloads we don't override
	
	virtual FArchive& operator<<(FName& Value) override;
	virtual FArchive& operator<<(FText& Value) override;
	virtual FArchive& operator<<(class UObject*& Value) override;
	virtual FArchive& operator<<(struct FObjectPtr& Value) override;

protected:
	
	FSampleTrackMemoryData& Data;
	TArray<UObject*> Objects;
};
