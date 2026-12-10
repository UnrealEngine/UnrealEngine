// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "Misc/AssertionMacros.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Net/Core/Connection/NetEnums.h"

#include <type_traits>


namespace UE::Net
{

/**
 * Class used to store a single analytics value.
 * Only supports integers or floating points for now.
 */
struct FNetMetric
{
public:
	
	enum class EDataType
	{
		None,
		Unsigned,
		Signed,
		Double,
	};

public:

	FNetMetric()
		: Double(0.0)
		, DataType(EDataType::None)
	{}

	template<typename T>
	FNetMetric(T InValue)
	{
		static_assert(std::is_integral_v<T> || std::is_floating_point_v<T>, "Only integers and floats are supported");

		if constexpr (std::is_integral_v<T> && std::is_signed_v<T>)
		{
			DataType = EDataType::Signed;
			Signed = InValue;
		}
		else if constexpr (std::is_integral_v<T> && std::is_unsigned_v<T>)
		{
			DataType = EDataType::Unsigned;
			Unsigned = InValue;
		}
		else if constexpr (std::is_floating_point_v<T>)
		{
			DataType = EDataType::Double;
			Double = InValue;
		}
	}

	template<typename T>
	void Set(T InValue)
	{
		static_assert(std::is_integral_v<T> || std::is_floating_point_v<T>, "Only integers and floats are supported");
		*this = FNetMetric(InValue);
	}

	EDataType GetDataType() const 
	{ 
		return DataType; 
	}

	int32 GetSigned() const
	{
		check(DataType == EDataType::Signed);
		return Signed;
	}

	uint32 GetUnsigned() const
	{
		check(DataType == EDataType::Unsigned);
		return Unsigned;
	}

	double GetDouble() const
	{
		check(DataType == EDataType::Double);
		return Double;
	}

private:

	union
	{
		uint32 Unsigned;
		int32 Signed;
		double Double;
	};

	EDataType DataType;
};

/**
* Collects network metrics and keeps track of their name.
*/
struct FNetMetrics
{
public:

	void EmplaceMetric(FName InName, FNetMetric&& InMetric)		{ Metrics.Emplace(InName, MoveTemp(InMetric)); }
	void AddMetric(FName InName, const FNetMetric& InMetric)	{ Metrics.Add(InName, InMetric); }

	const TMap<FName, FNetMetric>& GetMetrics() const { return Metrics; }

private:

	TMap<FName, FNetMetric> Metrics;
};

/** A single object that was blocked waiting on MustBeMapped references and/or CreationParents dependencies. */
struct FNetConnectionBlockageEntry
{
	/** Handle of the blocked object. Used to build a readable identifier when BlockedObjectName is NAME_None */
	FNetRefHandle BlockedObjectNetRefHandle;

	/** Type (class) name of the object whose replication was blocked, when it had been instantiated. NAME_None if it never resolved. */
	FName BlockedObjectName;

	/** Name of the topmost must-be-mapped reference the object was blocked on. NAME_None if the batch was never blocked by must-be-mapped references. */
	FName FirstPendingReferenceName;

	/** Name of the topmost still-missing creation-dependent parent. NAME_None if the batch was never blocked by creation parents. */
	FName BlockingParentReferenceName;

	/** How long the object was blocked, in seconds. */
	float BlockedSeconds = 0.0f;

	/** True if the blockage resolved; false if it was still unresolved when the analytics were gathered (BlockedSeconds is then a lower bound). */
	bool bResolved : 1 = true;
	/** bWasBlockedBy = seen at any point;*/
	bool bWasBlockedByMustBeMapped : 1 = false;
	bool bWasBlockedByCreationParents : 1 = false;
	/** bFinalBlocked = the values before the batch was resolved.*/
	bool bFinalBlockedByMustBeMapped : 1 = false;
	bool bFinalBlockedByCreationParents : 1 = false;

	/** Combined, human-readable string for a pair of blockage reasons, e.g. "BlockedByMustBeMapped|BlockedByCreationParents". */
	static FString BlockageTypesToString(bool bMustBeMapped, bool bCreationParents)
	{
		FString Result;
		if (bMustBeMapped)
		{
			Result += LexToString(ENetRefHandleError::BlockedByMustBeMapped);
		}
		if (bCreationParents)
		{
			if (!Result.IsEmpty())
			{
				Result += TEXT("|");
			}
			Result += LexToString(ENetRefHandleError::BlockedByCreationParents);
		}
		return Result;
	}

	/** Human-readable blocked object identifier: the type name if known, otherwise the net handle id. */
	FString GetBlockedObjectDisplayName() const
	{
		return BlockedObjectName.IsNone() ? BlockedObjectNetRefHandle.ToString() : BlockedObjectName.ToString();
	}
};

/**
 * Aggregated analytics about objects blocked on MustBeMapped references and/or CreationParents during
 * replication receive, which can be a knock on of long loading queues on the client. Accumulated per connection 
 * by FReplicationReader and consumed by the game as required (could be used to fire analytics or other tracking).
 */
struct FNetConnectionBlockageAnalytics
{
	/** Maximum number of worst-offender blockages retained in TopBlockages.*/
	int32 MaxTopBlockages = 5;

	/** Number of blocked objects recorded (resolved + unresolved). */
	int32 BlockedObjectCount = 0;

	/** Subset of BlockedObjectCount that was still parked when the analytics were gathered. */
	int32 UnresolvedCount = 0;

	/** Sum of all recorded blocked durations, in seconds. Divide by BlockedObjectCount for the average. */
	double TotalBlockedSeconds = 0.0;

	/** The longest blockages, sorted by descending BlockedSeconds, capped at MaxTopBlockages. */
	TArray<FNetConnectionBlockageEntry> TopBlockages;

	bool HasData() const
	{
		return BlockedObjectCount > 0;
	}

	double GetAverageBlockedSeconds() const
	{
		return BlockedObjectCount > 0 ? TotalBlockedSeconds / static_cast<double>(BlockedObjectCount) : 0.0;
	}

	/** Longest single blockage duration, in seconds. TopBlockages is sorted descending and never evicts the max, so the head is the global maximum. */
	double GetMaxBlockedSeconds() const
	{
		return TopBlockages.Num() > 0 ? TopBlockages[0].BlockedSeconds : 0.0;
	}

	/** Record a single blockage, updating counts/total and the Top-N list. The caller builds the entry (it has all the data). */
	void RecordBlockage(const FNetConnectionBlockageEntry& Entry)
	{
		// At least one contributing reason must be set, otherwise this isn't a blockage.
		ensure(Entry.bWasBlockedByMustBeMapped || Entry.bWasBlockedByCreationParents);

		++BlockedObjectCount;
		TotalBlockedSeconds += Entry.BlockedSeconds;
		if (!Entry.bResolved)
		{
			++UnresolvedCount;
		}

		InsertTopBlockage(Entry);
	}

	/** Merge another set of analytics into this one (sums counts/total, merges Top-N). */
	void Merge(const FNetConnectionBlockageAnalytics& Other)
	{
		// Use the size of the larger of the two lists in case they differ in capacity
		if (Other.MaxTopBlockages > MaxTopBlockages)
		{
			MaxTopBlockages = Other.MaxTopBlockages;
		}

		BlockedObjectCount += Other.BlockedObjectCount;
		UnresolvedCount += Other.UnresolvedCount;
		TotalBlockedSeconds += Other.TotalBlockedSeconds;

		for (const FNetConnectionBlockageEntry& Entry : Other.TopBlockages)
		{
			InsertTopBlockage(Entry);
		}
	}

	/** Clear all accumulated data. */
	void Reset()
	{
		BlockedObjectCount = 0;
		UnresolvedCount = 0;
		TotalBlockedSeconds = 0.0;
		TopBlockages.Reset();
	}

private:
	/** Insert an entry into TopBlockages, keeping it sorted by descending BlockedSeconds and capped at MaxTopBlockages. */
	void InsertTopBlockage(const FNetConnectionBlockageEntry& Entry)
	{
		// Keep TopBlockages sorted by descending BlockedSeconds, capped at MaxTopBlockages.
		if (TopBlockages.Num() >= MaxTopBlockages && Entry.BlockedSeconds <= TopBlockages.Last().BlockedSeconds)
		{
			// Already full and this entry isn't longer than the current smallest - ignore.
			return;
		}

		TopBlockages.Add(Entry);
		TopBlockages.Sort([](const FNetConnectionBlockageEntry& A, const FNetConnectionBlockageEntry& B)
		{
			return A.BlockedSeconds > B.BlockedSeconds;
		});

		if (TopBlockages.Num() > MaxTopBlockages)
		{
			TopBlockages.SetNum(MaxTopBlockages, EAllowShrinking::No);
		}
	}
};

} // end namespace UE::Net