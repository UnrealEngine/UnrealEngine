// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TagKey.h"
#include "VerseTagInstanceContainerTypeInfoIterator.h"

#include "VerseTagInstanceContainer.generated.h"

namespace verse { class tag; }

class UVerseTagBase;

USTRUCT()
struct FVerseTagInstanceContainer
{
public:
	GENERATED_BODY()

	// Note: We should probably implement ::Verse::Stm::OnRollback for the add/remove functions if this container ends up being used on the client.

	VERSETAGS_API FVerseTagKey AddTag(TNonNullPtr<verse::tag> TagInstance);
	VERSETAGS_API bool RemoveTag(const FVerseTagKey& TagKey);
	VERSETAGS_API bool RemoveAllTags(verse::castable_subtype<verse::tag> TagType);
	VERSETAGS_API bool RemoveAllTagsExcept(verse::castable_subtype<verse::tag> TagType);
	VERSETAGS_API bool RemoveAllTagsExcept(const TArray<verse::castable_subtype<verse::tag>>& TagTypes);
	VERSETAGS_API bool ContainsTag(verse::castable_subtype<verse::tag> TagType) const;
	VERSETAGS_API bool ContainsAllTags(const TArray<verse::castable_subtype<verse::tag>>& TagTypes) const;
	VERSETAGS_API bool ContainsAnyTag(const TArray<verse::castable_subtype<verse::tag>>& TagTypes) const;

	FVerseTagInstanceContainerTypeInfoIterator CreateTypeInfoIterator() const { return FVerseTagInstanceContainerTypeInfoIterator(*this); }

	// Allow serialization from a FVerseTagTypeInfoContainer to FVerseTagInstanceContainer.
	VERSETAGS_API bool SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot);

	// Text import keeps the entries as class default objects, so a details-panel paste references tag types instead of instancing them.
	VERSETAGS_API bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);

	// Returns human readable string representing contents of this container
	VERSETAGS_API FString ToString() const;

private:
	friend class FVerseTagInstanceContainerEditorUtil;
	friend class FVerseTagInstanceContainerTypeInfoIterator;

	UPROPERTY(SaveGame, Instanced, ExperimentalOverridableLogic)
	TMap<int64, TObjectPtr<UVerseTagBase>> InternalTags;
};

template<>
struct TStructOpsTypeTraits<FVerseTagInstanceContainer> : public TStructOpsTypeTraitsBase2<FVerseTagInstanceContainer>
{
	enum
	{
		WithStructuredSerializeFromMismatchedTag = true,
		WithImportTextItem = true,
	};
};

#if WITH_EDITOR
class FVerseTagInstanceContainerEditorUtil
{
public:
	VERSETAGS_API static FVerseTagKey AddCDOTagOfType(const FVerseTagTypeInfo& TagType, TNonNullPtr<FVerseTagInstanceContainer> Container, TNonNullPtr<UObject> Owner, FEditPropertyChain& PrePropertyChain, FEditPropertyChain& PostPropertyChain);
	VERSETAGS_API static bool RemoveTag(const FVerseTagKey& TagKey, TNonNullPtr<FVerseTagInstanceContainer> Container, TNonNullPtr<UObject> Owner, FEditPropertyChain& PrePropertyChain, FEditPropertyChain& PostPropertyChain);
	VERSETAGS_API static void ClearTags(TNonNullPtr<FVerseTagInstanceContainer> Container, TNonNullPtr<UObject> Owner, FEditPropertyChain& PrePropertyChain, FEditPropertyChain& PostPropertyChain);

	VERSETAGS_API static TArray<FVerseTagKey> FindTagKeysForType(const FVerseTagTypeInfo& TagType, const TNonNullPtr<const FVerseTagInstanceContainer> Container);
	VERSETAGS_API static TArray<FVerseTagKey> FindTagKeysForInvalidInstances(const TNonNullPtr<const FVerseTagInstanceContainer> Container);

private:
	static void DispatchPreEditTagsChange(TNonNullPtr<UObject> Owner, FEditPropertyChain& PrePropertyChain);
	static void DispatchPostEditTagsChange(TNonNullPtr<UObject> Owner, FEditPropertyChain& PostPropertyChain, const EPropertyChangeType::Type MapOperation, const int32 ArrayIndex = 0);
	static int32 FindMapIndex(const TNonNullPtr<const FVerseTagInstanceContainer> Container, const FVerseTagKey& Key);
};
#endif
