// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseTagTypeInfo.h"

#include "VerseTagTypeInfoContainer.generated.h"

#define UE_API VERSETAGS_API

USTRUCT()
struct FVerseTagTypeInfoContainer
{
public:
	GENERATED_BODY()

	friend FArchive& operator<<(FArchive& Ar, FVerseTagTypeInfoContainer& Tag)
	{
		Ar << Tag.InternalTags;
		return Ar;
	}
	
	static UE_API bool Equals(const FVerseTagTypeInfoContainer& Left, const FVerseTagTypeInfoContainer& Right);

	/**
	 * Returns true if any tag in this container matches TagToCheck exactly or is a child of TagToCheck
	 * e.g. 'Weapon_Type_Ranged_Tag' would return true if matched against 'Weapon_Type_Tag'
	 */
	UE_API bool Has(const FVerseTagTypeInfo& TagToCheck) const;

	// Returns true if this container holds TagToCheck itself; unlike Has, a child of TagToCheck does not count
	UE_API bool HasExact(const FVerseTagTypeInfo& TagToCheck) const;

	// Returns true if ANY tag in ContainerToCheck  exactly matches (or is a child of) any tag in this container
	UE_API bool HasAny(const FVerseTagTypeInfoContainer& ContainerToCheck) const;

	// Returns true if ALL tags in ContainerToCheck exactly match (or are children of) tags found in this container
	UE_API bool HasAll(const FVerseTagTypeInfoContainer& ContainerToCheck) const;

	// Returns a new container explicitly containing the tag types of this container and all of their parent tags
	UE_API FVerseTagTypeInfoContainer GetParentTagTypes() const;

	// Container functionality
	UE_API void AddTag(const FVerseTagTypeInfo& Tag);
	UE_API bool RemoveTag(const FVerseTagTypeInfo& Tag);
	UE_API void AppendTags(const FVerseTagTypeInfoContainer& Tags);
	UE_API void RemoveTags(const FVerseTagTypeInfoContainer& Tags);
	UE_API void Reset();
	UE_API void ResetWithSlack(int64 Slack);
	UE_API int32 Num() const;

	UE_API TArray<FVerseTagTypeInfo>::TConstIterator CreateTypeInfoIterator() const;
	
	// Returns human readable string representing contents of this container
	UE_API FString ToString() const;

private: 
	UPROPERTY(EditAnywhere, Category=Tags)
	TArray<FVerseTagTypeInfo> InternalTags;
};

#undef UE_API
