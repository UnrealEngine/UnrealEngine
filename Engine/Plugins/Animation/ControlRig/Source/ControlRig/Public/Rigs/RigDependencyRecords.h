// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "RigHierarchyElements.h"

#define UE_API CONTROLRIG_API

struct FRigHierarchyRecord
{
	FRigHierarchyRecord()
		: Index(INDEX_NONE)
		, MetadataName(NAME_None)
	{
	}

	FRigHierarchyRecord(int32 InIndex, const FName& InMetadataName = NAME_None)
		: Index(InIndex)
		, MetadataName(InMetadataName)
	{
	}
	
	bool IsValid() const
	{
		return Index != INDEX_NONE;
	}

	bool IsElement() const
	{
		return IsValid() && MetadataName.IsNone();
	}

	bool IsMetadata() const
	{
		return IsValid() && !MetadataName.IsNone();
	}

	bool operator==(const FRigHierarchyRecord& InRecord) const
	{
		return Index == InRecord.Index && MetadataName == InRecord.MetadataName;
	}

	bool operator <(const FRigHierarchyRecord& InRecord) const
	{
		if (Index < InRecord.Index)
		{
			return true;
		}
		if (Index > InRecord.Index)
		{
			return false;
		}
		return MetadataName.Compare(InRecord.MetadataName) < 0;
	}

	bool operator >(const FRigHierarchyRecord& InRecord) const
	{
		if (Index > InRecord.Index)
		{
			return true;
		}
		if (Index < InRecord.Index)
		{
			return false;
		}
		return MetadataName.Compare(InRecord.MetadataName) > 0;
	}

	int32 Index;
	FName MetadataName;
};

typedef TMap<FRigHierarchyRecord, TArray<FRigHierarchyRecord>> TRigHierarchyDependencyMap;
typedef TPair<FRigHierarchyRecord, TArray<FRigHierarchyRecord>> TRigHierarchyDependencyMapPair;

inline uint32 GetTypeHash(const FRigHierarchyRecord& InRecord)
{
	return HashCombine(GetTypeHash(InRecord.Index), GetTypeHash(InRecord.MetadataName));
}

struct FInstructionRecord
{
	FInstructionRecord()
		: InstructionIndex(INDEX_NONE)
		, SliceIndex(INDEX_NONE)
		, ElementIndex(INDEX_NONE)
		, TransformType(ERigTransformType::CurrentLocal)
		, VM(NAME_None)
		, MetadataName(NAME_None)
	{
	}

	FInstructionRecord(int32 InInstructionIndex, int32 InSliceIndex, int32 InElementIndex, ERigTransformType::Type InTransformType, const FName& InVM = NAME_None, const FName& InMetadataName = NAME_None)
		:InstructionIndex(InInstructionIndex)
		, SliceIndex(InSliceIndex)
		, ElementIndex(InElementIndex)
		, TransformType(InTransformType)
		, VM(InVM)
		, MetadataName(InMetadataName)
	{
	}

	bool operator==(const FInstructionRecord& InRecord) const
	{
		return InstructionIndex == InRecord.InstructionIndex &&
			SliceIndex == InRecord.SliceIndex &&
			ElementIndex == InRecord.ElementIndex &&
			TransformType == InRecord.TransformType &&
			VM == InRecord.VM &&
			MetadataName == InRecord.MetadataName;
	}

	bool operator <(const FInstructionRecord& InRecord) const
	{
		if (InstructionIndex < InRecord.InstructionIndex)
		{
			return true;
		}
		if (InstructionIndex > InRecord.InstructionIndex)
		{
			return false;
		}
		if (SliceIndex < InRecord.SliceIndex)
		{
			return true;
		}
		if (SliceIndex > InRecord.SliceIndex)
		{
			return false;
		}
		if (ElementIndex < InRecord.ElementIndex)
		{
			return true;
		}
		if (ElementIndex > InRecord.ElementIndex)
		{
			return false;
		}
		if (TransformType < InRecord.TransformType)
		{
			return true;
		}
		if (TransformType > InRecord.TransformType)
		{
			return false;
		}
		const int32 VMComp = VM.Compare(InRecord.VM);
		if (VMComp < 0)
		{
			return true;
		}
		if (VMComp > 0)
		{
			return false;
		}
		return MetadataName.Compare(InRecord.MetadataName) < 0;
	}

	bool operator >(const FInstructionRecord& InRecord) const
	{
		if (InstructionIndex > InRecord.InstructionIndex)
		{
			return true;
		}
		if (InstructionIndex < InRecord.InstructionIndex)
		{
			return false;
		}
		if (SliceIndex > InRecord.SliceIndex)
		{
			return true;
		}
		if (SliceIndex < InRecord.SliceIndex)
		{
			return false;
		}
		if (ElementIndex > InRecord.ElementIndex)
		{
			return true;
		}
		if (ElementIndex < InRecord.ElementIndex)
		{
			return false;
		}
		if (TransformType > InRecord.TransformType)
		{
			return true;
		}
		if (TransformType < InRecord.TransformType)
		{
			return false;
		}
		const int32 VMComp = VM.Compare(InRecord.VM);
		if (VMComp > 0)
		{
			return true;
		}
		if (VMComp < 0)
		{
			return false;
		}
		return MetadataName.Compare(InRecord.MetadataName) > 0;
	}

	int32 InstructionIndex;
	int32 SliceIndex;
	int32 ElementIndex;
	ERigTransformType::Type TransformType;
	FName VM;
	FName MetadataName;
};

inline uint32 GetTypeHash(const FInstructionRecord& InRecord)
{
	uint32 Hash = HashCombine(GetTypeHash(InRecord.InstructionIndex), GetTypeHash(InRecord.SliceIndex));
	Hash = HashCombine(Hash, GetTypeHash(InRecord.ElementIndex));
	Hash = HashCombine(Hash, GetTypeHash(static_cast<int32>(InRecord.TransformType)));
	Hash = HashCombine(Hash, GetTypeHash(InRecord.VM));
	Hash = HashCombine(Hash, GetTypeHash(InRecord.MetadataName));
	return Hash;
}

typedef TMap<FInstructionRecord, TArray<FInstructionRecord>> TInstructionRecordMap;
typedef TPair<FInstructionRecord, TArray<FInstructionRecord>> TInstructionRecordMapPair;

#undef UE_API
