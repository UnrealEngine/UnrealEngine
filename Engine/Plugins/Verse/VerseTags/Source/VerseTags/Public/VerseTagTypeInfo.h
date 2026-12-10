// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SubclassOf.h"
#include "VerseTagTypeInfo.generated.h"

#define UE_API VERSETAGS_API

class UVerseTagBase;

namespace UE::Core
{
	struct FVersePath;
}

USTRUCT()
struct FVerseTagTypeInfo
{
public:

	GENERATED_BODY()

	FVerseTagTypeInfo() = default;
	UE_API FVerseTagTypeInfo(const TSubclassOf<UVerseTagBase>& InTag);
	
	friend FArchive& operator<<(FArchive& Ar, FVerseTagTypeInfo& Tag)
	{
		Ar << Tag.InternalTag;
		return Ar;
	}
	
	// Returns true if internals are set up correctly to reference a valid tag, false otherwise
	UE_API bool IsValid() const;

	// Returns true if internals are set up correctly to reference a valid tag that can be instantiated and
	// used where Verse requires a castable tag type, false otherwise (invalid, abstract or parametric)
	UE_API bool IsInstantiable() const;
	
	// Returns true if the tag is universally accessible according to Verse, false otherwise
	UE_API bool IsUniversallyAccessible() const;

	// Returns true if the tag is declared epic_internal or in an internal module, false otherwise.
	UE_API bool IsEpicInternal() const;

	/**
	 * Returns true if this tag type info matches QueryTag exactly or is a child of QueryTag
	 * e.g. 'Weapon_Type_Ranged_Tag' would return true if matched against 'Weapon_Type_Tag'
	*/
	UE_API bool MatchesTag(const FVerseTagTypeInfo& QueryTag) const;

	/** Operators */
	UE_API bool operator==(FVerseTagTypeInfo const& Other) const;
	UE_API bool operator!=(FVerseTagTypeInfo const& Other) const;

	/** Used so we can have a TMap of this struct */
	VERSETAGS_API friend uint32 GetTypeHash(const FVerseTagTypeInfo& Tag);

	// Get internal type.
	UE_API const TSubclassOf<UVerseTagBase>& GetInternalType() const;

	// Returns the name of the tag class, NAME_None when no tag class is set
	UE_API FName GetFName() const;

#if WITH_EDITORONLY_DATA
	// Returns the display name of the tag class
	UE_API FText GetTagDisplayName() const;
#endif

	// Returns the Verse path of the tag class
	UE_API UE::Core::FVersePath GetTagVersePath() const;

	// Returns all tags which represent parents of this tag
	UE_API void GetParentTagTypes(TArray<FVerseTagTypeInfo>& OutArray) const;

	// Returns the name of the tag class as a string
	UE_API FString ToString() const;

private:
	UPROPERTY(EditAnywhere, Category=Tag)
	TSubclassOf<UVerseTagBase> InternalTag;
};

#undef UE_API
