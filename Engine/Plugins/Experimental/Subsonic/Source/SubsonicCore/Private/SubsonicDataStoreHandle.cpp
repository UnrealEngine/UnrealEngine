// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicDataStoreHandle.h"

#include "StructUtils/PropertyBag.h"
#include "SubsonicBindingUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicParameterStore.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"


namespace UE::Subsonic::Core::DataStoreNames
{
#if WITH_EDITOR
	namespace DataStoreNamesPrivate
	{
		// Deep enough for any action layout; guards against a pathological nesting of structs.
		constexpr int32 MaxSlotDepth = 8;

		void AppendAudioHandleSlots(const UStruct& Struct, FName PathPrefix, int32 Depth, TArray<FAudioHandleSlot>& OutSlots)
		{
			for (TFieldIterator<FStructProperty> PropertyIt(&Struct); PropertyIt; ++PropertyIt)
			{
				const FStructProperty* StructProperty = *PropertyIt;
				const FName MemberPath = PathPrefix.IsNone()
					? StructProperty->GetFName()
					: BindingUtils::MakePathName({ PathPrefix, StructProperty->GetFName() });

				if (IsAudioHandleType(StructProperty->Struct))
				{
					OutSlots.Add({ .MemberPath = MemberPath, .HandleType = StructProperty->Struct });
				}
				else if (StructProperty->Struct && Depth < MaxSlotDepth)
				{
					AppendAudioHandleSlots(*StructProperty->Struct, MemberPath, Depth + 1, OutSlots);
				}
			}
		}
	} // namespace DataStoreNamesPrivate
#endif // WITH_EDITOR

	bool IsAudioHandleType(const UScriptStruct* Struct)
	{
		const UScriptStruct* BaseStruct = FDataStoreHandle::StaticStruct();
		return Struct && Struct != BaseStruct && Struct->IsChildOf(BaseStruct);
	}

	const UScriptStruct* GetAudioHandleType(const FPropertyBagPropertyDesc& Desc)
	{
		if (Desc.ValueType != EPropertyBagPropertyType::Struct || !Desc.ContainerTypes.IsEmpty())
		{
			return nullptr;
		}

		const UScriptStruct* Struct = Cast<const UScriptStruct>(Desc.ValueTypeObject);
		return IsAudioHandleType(Struct) ? Struct : nullptr;
	}

	bool IsAudioHandleParameter(const FPropertyBagPropertyDesc& Desc)
	{
		return GetAudioHandleType(Desc) != nullptr;
	}

	void NormalizeTags(TArray<FName>& InOutTags)
	{
		InOutTags.Remove(NAME_None);

		// Stable, so tags that differ only in case keep their order for the loop below.
		InOutTags.StableSort([](const FName& A, const FName& B)
		{
			return A.LexicalLess(B);
		});

		// FName equality ignores case, so tags differing only in case collapse to the first spelling.
		for (int32 Index = InOutTags.Num() - 1; Index > 0; --Index)
		{
			if (InOutTags[Index] == InOutTags[Index - 1])
			{
				InOutTags.RemoveAt(Index);
			}
		}
	}

	const FDataStoreHandle* FindAudioHandle(const FSubsonicParameterStore& Store, const FPropertyBagPropertyDesc& Desc)
	{
		const uint8* BagMemory = Store.GetConstParameters().GetValue().GetMemory();
		if (!BagMemory || !Desc.CachedProperty || !IsAudioHandleParameter(Desc))
		{
			return nullptr;
		}

		return Desc.CachedProperty->ContainerPtrToValuePtr<const FDataStoreHandle>(BagMemory);
	}

	void AppendAudioHandleTags(const FSubsonicParameterStore& Store, TArray<FName>& InOutTags)
	{
		const UPropertyBag* BagStruct = Store.GetConstParameters().GetPropertyBagStruct();
		if (!BagStruct)
		{
			return;
		}

		for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
		{
			if (const FDataStoreHandle* Value = FindAudioHandle(Store, Desc))
			{
				for (const FName Tag : Value->Tags)
				{
					InOutTags.AddUnique(Tag);
				}
			}
		}
	}

#if WITH_EDITOR
	TArray<FAudioHandleSlot> FindAudioHandleSlots(const UScriptStruct& ActionStruct)
	{
		TArray<FAudioHandleSlot> Slots;
		DataStoreNamesPrivate::AppendAudioHandleSlots(ActionStruct, NAME_None, 0, Slots);
		return Slots;
	}

	TArray<FAudioHandleSlot> FindUsedAudioHandleSlots(const UScriptStruct& ActionStruct, const FSubsonicEventActionBase& Action)
	{
		TArray<FAudioHandleSlot> Slots = FindAudioHandleSlots(ActionStruct);
		Slots.RemoveAll([&Action](const FAudioHandleSlot& Slot)
		{
			FString MemberPath = Slot.MemberPath.ToString();
			int32 DotIndex = INDEX_NONE;
			if (MemberPath.FindChar(TEXT('.'), DotIndex))
			{
				MemberPath.LeftInline(DotIndex);
			}
			return !Action.IsPropertyVisible(FName(MemberPath));
		});
		return Slots;
	}
#endif // WITH_EDITOR
} // namespace UE::Subsonic::Core::DataStoreNames
