// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "VerseTagTypeInfoContainer.h"

#include "Simulation.Tags.tag_container.gen.h"
#include "VerseTags.Tags.gen.h"

#include "TagContainer.generated.h"

#define UE_API VERSETAGS_API

struct FVerseTagTypeInfo;
struct FVerseTagTypeInfoContainer;

UCLASS(MinimalAPI, Abstract)
class UVerseTagContainerBase : public UObject
{
	GENERATED_BODY()

public:

	UE_API const FVerseTagTypeInfoContainer& GetNativeTagContainer() const;

	UE_API void AddTag(const FVerseTagTypeInfo& Tag);
	UE_API TOptional<EVerseTrue> RemoveTag(const FVerseTagTypeInfo& Tag);
	UE_API void AppendTags(const FVerseTagTypeInfoContainer& Tags);
	UE_API void RemoveTags(const FVerseTagTypeInfoContainer& Tags);
	UE_API TOptional<EVerseTrue> Has(const FVerseTagTypeInfo& Tag) const;
	UE_API TOptional<EVerseTrue> HasAny(const FVerseTagTypeInfoContainer& Tags) const;
	UE_API TOptional<EVerseTrue> HasAll(const FVerseTagTypeInfoContainer& Tags) const;
	UE_API virtual void Reset();
	UE_API virtual void ResetWithSlack(int64 slack);
	UE_API virtual int64 Num();

protected:

	FVerseTagTypeInfoContainer InternalTags;
};

namespace verse
{
	class tag_container : public UVerseTagContainerBase
	{
		TAG_CONTAINER_BODY()

	public:

		// Native
		static UE_API TNonNullPtr<tag_container> CreateFromTags(const FVerseTagTypeInfoContainer& InTags);
		static UE_API TNonNullPtr<tag_container> CreateFromTags(TArray<TNonNullPtr<verse::tag>> const& InTags);
		static UE_API FVerseTagTypeInfoContainer CreateNativeTagContainerFromTags(TArray<TNonNullPtr<verse::tag>> const& InTags);

		// Verse API
		UE_API void Add(TNonNullPtr<verse::tag> Tag);
		UE_API TOptional<EVerseTrue> Remove(TNonNullPtr<verse::tag> Tag);
		UE_API void Add(TArray<TNonNullPtr<verse::tag>> const& Tags);
		UE_API void Remove(TArray<TNonNullPtr<verse::tag>> const& Tags);
		UE_API void Add(TNonNullPtr<verse::tag_container> Tags);
		UE_API void Remove(TNonNullPtr<verse::tag_container> Tags);
		UE_API TOptional<EVerseTrue> Has(TNonNullPtr<verse::tag> Tag);
		UE_API TOptional<EVerseTrue> HasAny(TArray<TNonNullPtr<verse::tag>> const& InTags);
		UE_API TOptional<EVerseTrue> HasAll(TArray<TNonNullPtr<verse::tag>> const& InTags);
		UE_API TOptional<EVerseTrue> HasAny(TNonNullPtr<verse::tag_container> InTags);
		UE_API TOptional<EVerseTrue> HasAll(TNonNullPtr<verse::tag_container> InTags);
		UE_API virtual void Reset() override;
		UE_API virtual void ResetWithSlack(int64 slack) override;
		UE_API virtual int64 Num() override;
		UE_API TArray<TNonNullPtr<verse::tag>> GetTags();
	};
}

#undef UE_API
