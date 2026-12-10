// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTagInstanceContainer.h"

#include "Tag.h"
#include "VerseTagsLogging.h"
#include "VerseTagTypeInfoContainer.h"
#include "VerseVM/VVMContentScope.h"

#include "Simulation.Tags.tag_instance_container.gen.h"
#include "Simulation.Tags.tag_instance_container.gen.ipp"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTagInstanceContainer)

FVerseTagKey FVerseTagInstanceContainer::AddTag(TNonNullPtr<verse::tag> TagInstance)
{
	const FVerseTagKey NewKey;
	InternalTags.Add(NewKey.InternalKey, TagInstance.Get());
	return NewKey;
}

bool FVerseTagInstanceContainer::RemoveTag(const FVerseTagKey& TagKey)
{
	const int NumTagsRemoved = InternalTags.Remove(TagKey.InternalKey);
	return NumTagsRemoved > 0;
}

bool FVerseTagInstanceContainer::RemoveAllTags(verse::castable_subtype<verse::tag> TagType)
{
	int NumTagsRemoved = 0;
	int NumNullptrsRemoved = 0;
	for (auto It = InternalTags.CreateIterator(); It; ++It)
	{
		const UVerseTagBase* TagInstance = It.Value();
		if (TagInstance)
		{
			 if (TagType.IsTypeOf(TagInstance))
			 {
				 ++NumTagsRemoved;
				 It.RemoveCurrent();
			 }

			 continue;
		}
		
		VERSETAGS_LOGF(Warning, "Removing nullptr tag from a %ls, this should never happen.", *FVerseTagInstanceContainer::StaticStruct()->GetPathName());

		++NumNullptrsRemoved;
		It.RemoveCurrent();
	}
	
	return NumTagsRemoved - NumNullptrsRemoved > 0;
}

bool FVerseTagInstanceContainer::RemoveAllTagsExcept(verse::castable_subtype<verse::tag> TagType)
{
	int NumTagsRemoved = 0;
	int NumNullptrsRemoved = 0;
	for (auto It = InternalTags.CreateIterator(); It; ++It)
	{
		const UVerseTagBase* TagInstance = It.Value();
		if (TagInstance)
		{
			if (!TagType.IsTypeOf(TagInstance))
			{
				++NumTagsRemoved;
				It.RemoveCurrent();
			}

			continue;
		}

		VERSETAGS_LOGF(Warning, "Removing nullptr tag from a %ls, this should never happen.", *FVerseTagInstanceContainer::StaticStruct()->GetPathName());

		++NumNullptrsRemoved;
		It.RemoveCurrent();
	}

	return NumTagsRemoved - NumNullptrsRemoved > 0;
}

bool FVerseTagInstanceContainer::RemoveAllTagsExcept(const TArray<verse::castable_subtype<verse::tag>>& TagTypes)
{
	int NumTagsRemoved = 0;
	int NumNullptrsRemoved = 0;
	for (auto It = InternalTags.CreateIterator(); It; ++It)
	{
		const UVerseTagBase* TagInstance = It.Value();
		if (TagInstance)
		{
			bool bTypeFound = false;
			for (const verse::castable_subtype<verse::tag>& TagType : TagTypes)
			{
				if (TagType.IsTypeOf(TagInstance))
				{
					bTypeFound = true;
					break;
				}
			}

			if (!bTypeFound)
			{
				++NumTagsRemoved;
				It.RemoveCurrent();
			}

			continue;
		}

		VERSETAGS_LOGF(Warning, "Removing nullptr tag from a %ls, this should never happen.", *FVerseTagInstanceContainer::StaticStruct()->GetPathName());

		++NumNullptrsRemoved;
		It.RemoveCurrent();
	}

	return NumTagsRemoved - NumNullptrsRemoved > 0;

}

bool FVerseTagInstanceContainer::ContainsTag(verse::castable_subtype<verse::tag> TagType) const
{
	for (auto It = InternalTags.CreateConstIterator(); It; ++It)
	{
		const UVerseTagBase* TagInstance = It.Value();
		if (TagInstance && TagType.IsTypeOf(TagInstance))
		{
			return true;
		}
	}

	return false;
}

bool FVerseTagInstanceContainer::ContainsAllTags(const TArray<verse::castable_subtype<verse::tag>>& TagTypes) const
{
	for (const verse::castable_subtype<verse::tag>& T : TagTypes)
	{
		if (!ContainsTag(T))
		{
			return false;
		}
	}

    // ContainsAll asks a Universal question: "For every item in this input, is it in my set?" 
    // If there are zero items in the input, there are no items to fail the check. The condition passes by default. It returns true.
	return true;
}

bool FVerseTagInstanceContainer::ContainsAnyTag(const TArray<verse::castable_subtype<verse::tag>>& TagTypes) const
{
	for (const verse::castable_subtype<verse::tag>& T : TagTypes)
	{
		if (ContainsTag(T))
		{
			return true;
		}
	}

	// ContainsAny asks an Existential question: "Does there exist at least one item in this input that is also in my set?"
	// If the input is empty, you cannot produce "at least one" item. Because you cannot find a single overlapping element, the statement is completely false. It must return false
	return false;
}

bool FVerseTagInstanceContainer::SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot)
{
	static const FName NAME_FVerseTagTypeInfoContainer = *FVerseTagTypeInfoContainer::StaticStruct()->GetName();

	if (Tag.GetType().IsStruct(NAME_FVerseTagTypeInfoContainer))
	{
		FProperty* Property = Tag.GetProperty();
		FSerializedPropertyScope SerializedProperty(Slot.GetUnderlyingArchive(), Property);
		FVerseTagTypeInfoContainer TypeInfoContainer;
		::StaticStruct<FVerseTagTypeInfoContainer>()->SerializeItem(Slot, &TypeInfoContainer, nullptr);

		InternalTags.Reserve(TypeInfoContainer.Num());
		for (auto It = TypeInfoContainer.CreateTypeInfoIterator(); It; ++It)
		{
			const FVerseTagTypeInfo TagType = *It;
			if (TagType.IsInstantiable())
			{
				TNonNullPtr<verse::tag> TagCDO = TagType.GetInternalType().Get()->GetDefaultObject<verse::tag>();
				AddTag(TagCDO);
			}
		}

		return true;
	}

	return false;
}

bool FVerseTagInstanceContainer::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	const TCHAR* Result = StaticStruct()->ImportText(Buffer, this, Parent, PortFlags & ~PPF_InstanceSubobjects, ErrorText, StaticStruct()->GetName(), /*bAllowNativeOverride*/ false);
	if (!Result)
	{
		return false;
	}
	Buffer = Result;

	for (TPair<int64, TObjectPtr<UVerseTagBase>>& Entry : InternalTags)
	{
		if (Entry.Value && !Entry.Value->HasAnyFlags(RF_ClassDefaultObject))
		{
			Entry.Value = Entry.Value->GetClass()->GetDefaultObject<UVerseTagBase>();
		}
	}
	return true;
}

FString FVerseTagInstanceContainer::ToString() const
{
	FString DiagnosticString;
	if (InternalTags.IsEmpty())
	{
		DiagnosticString += TEXT("Empty");
	}
	else
	{
		for (auto It = InternalTags.CreateConstIterator(); It;)
		{
			const int64 TagKey = It.Key();
			const UVerseTagBase* TagInstance = It.Value();
			DiagnosticString += TEXT("{");
			DiagnosticString += LexToString(TagKey);
			DiagnosticString += TEXT(", ");
			DiagnosticString += GetFullNameSafe(TagInstance);
			DiagnosticString += TEXT("}");
			if (++It)
			{
				DiagnosticString += TEXT("\n");
			}
		}
	}

	return DiagnosticString;
}

#if WITH_EDITOR

FVerseTagKey FVerseTagInstanceContainerEditorUtil::AddCDOTagOfType(const FVerseTagTypeInfo& TagType, TNonNullPtr<FVerseTagInstanceContainer> Container, TNonNullPtr<UObject> Owner, FEditPropertyChain& PrePropertyChain, FEditPropertyChain& PostPropertyChain)
{
	DispatchPreEditTagsChange(Owner, PrePropertyChain);
	TNonNullPtr<verse::tag> TagCDO = TagType.GetInternalType().Get()->GetDefaultObject<verse::tag>();
	const FVerseTagKey Key = Container->AddTag(TagCDO);
	const int32 Index = FindMapIndex(Container, Key);
	DispatchPostEditTagsChange(Owner, PostPropertyChain, EPropertyChangeType::ArrayAdd, Index);
	return Key;
}

bool FVerseTagInstanceContainerEditorUtil::RemoveTag(const FVerseTagKey& TagKey, TNonNullPtr<FVerseTagInstanceContainer> Container, TNonNullPtr<UObject> Owner, FEditPropertyChain& PrePropertyChain, FEditPropertyChain& PostPropertyChain)
{
	const int32 Index = FindMapIndex(Container, TagKey);
	if (Index != INDEX_NONE)
	{
		DispatchPreEditTagsChange(Owner, PrePropertyChain);
		Container->InternalTags.Remove(TagKey.InternalKey);
		DispatchPostEditTagsChange(Owner, PostPropertyChain, EPropertyChangeType::ArrayRemove, Index);

		return true;
	}

	return false;
}

TArray<FVerseTagKey> FVerseTagInstanceContainerEditorUtil::FindTagKeysForType(const FVerseTagTypeInfo& TagType, const TNonNullPtr<const FVerseTagInstanceContainer> Container)
{
	TArray<FVerseTagKey> Keys;
	for (auto It = Container->InternalTags.CreateConstIterator(); It; ++It)
	{
		if (const UVerseTagBase* TagInstance = It.Value())
		{
			const FVerseTagTypeInfo TagTypeIt(TagInstance->GetClass());
			if (TagTypeIt.MatchesTag(TagType))
			{
				Keys.Add(FVerseTagKey(It.Key()));
			}
		}
	}

	return Keys;
}

TArray<FVerseTagKey> FVerseTagInstanceContainerEditorUtil::FindTagKeysForInvalidInstances(const TNonNullPtr<const FVerseTagInstanceContainer> Container)
{
	TArray<FVerseTagKey> Keys;
	for (auto It = Container->InternalTags.CreateConstIterator(); It; ++It)
	{
		if (const UVerseTagBase* TagInstance = It.Value())
		{
			const FVerseTagTypeInfo TagTypeIt(TagInstance->GetClass());
			if (!TagTypeIt.IsValid())
			{
				Keys.Add(FVerseTagKey(It.Key()));
			}
		}
		else
		{
			Keys.Add(FVerseTagKey(It.Key()));
		}
	}

	return Keys;
}

void FVerseTagInstanceContainerEditorUtil::ClearTags(TNonNullPtr<FVerseTagInstanceContainer> Container, TNonNullPtr<UObject> Owner, FEditPropertyChain& PrePropertyChain, FEditPropertyChain& PostPropertyChain)
{
	DispatchPreEditTagsChange(Owner, PrePropertyChain);
	Container->InternalTags.Reset();
	DispatchPostEditTagsChange(Owner, PostPropertyChain, EPropertyChangeType::ArrayClear);
}

void FVerseTagInstanceContainerEditorUtil::DispatchPreEditTagsChange(TNonNullPtr<UObject> Owner, FEditPropertyChain& PrePropertyChain)
{
	static const FName InternalTagsPropertyName = GET_MEMBER_NAME_STRING_CHECKED(FVerseTagInstanceContainer, InternalTags);
	FProperty* InternalTagsProperty = FindFProperty<FProperty>(FVerseTagInstanceContainer::StaticStruct(), InternalTagsPropertyName);
	if (ensure(InternalTagsProperty))
	{
		PrePropertyChain.AddTail(InternalTagsProperty);
		PrePropertyChain.SetActivePropertyNode(InternalTagsProperty);

		Owner->PreEditChange(PrePropertyChain);
	}
}

void FVerseTagInstanceContainerEditorUtil::DispatchPostEditTagsChange(TNonNullPtr<UObject> Owner, FEditPropertyChain& PostPropertyChain, const EPropertyChangeType::Type MapOperation, const int32 ArrayIndex /*= 0*/)
{
	static const FName InternalTagsPropertyName = GET_MEMBER_NAME_STRING_CHECKED(FVerseTagInstanceContainer, InternalTags);
	FProperty* InternalTagsProperty = FindFProperty<FProperty>(FVerseTagInstanceContainer::StaticStruct(), InternalTagsPropertyName);
	if (ensure(InternalTagsProperty))
	{
		PostPropertyChain.AddTail(InternalTagsProperty);
		PostPropertyChain.SetActivePropertyNode(InternalTagsProperty);
		
		FPropertyChangedEvent Event(InternalTagsProperty);
		Event.ObjectIteratorIndex = 0;
		TMap<FPropertyChangeEventContainerKey, int32> ArrayIndexMap;

		switch (MapOperation)
		{
			case EPropertyChangeType::ArrayAdd:
			{
				ArrayIndexMap.Add(InternalTagsProperty, ArrayIndex);
				Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndexMap, 1));
				Event.ChangeType = MapOperation;
				break;
			}

			case EPropertyChangeType::ArrayRemove:
			{
				ArrayIndexMap.Add(InternalTagsProperty, ArrayIndex);
				Event.SetArrayIndexPerObject(MakeArrayView(&ArrayIndexMap, 1));
				Event.ChangeType = MapOperation;
				break;
			}

			case EPropertyChangeType::ArrayClear:
			{
				Event.ChangeType = MapOperation;
				break;
			}

			default:
			{
				VERSETAGS_LOGF(Error, "Unknown MapOperation %d.", MapOperation);
			}
		}

		FPropertyChangedChainEvent ChainEvent(PostPropertyChain, Event);
		Owner->PostEditChangeChainProperty(ChainEvent);
	}
}

int32 FVerseTagInstanceContainerEditorUtil::FindMapIndex(const TNonNullPtr<const FVerseTagInstanceContainer> Container, const FVerseTagKey& Key)
{
	int32 Index = -1;
	for (auto It = Container->InternalTags.CreateConstIterator(); It; ++It)
	{
		++Index;
		if (It.Key() == Key.InternalKey)
		{
			return Index;
		}
	}

	return INDEX_NONE;
}

#endif
