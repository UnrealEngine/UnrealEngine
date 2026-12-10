// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/UnrealType.h"
#include "Misc/UObjectToken.h"
#include "UObject/PropertyOptional.h"
#include "UObject/SoftObjectPath.h"
#include "Serialization/ArchiveUObjectFromStructuredArchive.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"

DEFINE_LOG_CATEGORY(LogType);

ENUM_CLASS_FLAGS(FPropertyValueIterator::EPropertyValueFlags)

#define EPropertyValueFlags_ContainerMask (EPropertyValueFlags::IsOptional | EPropertyValueFlags::IsArray | EPropertyValueFlags::IsMap | EPropertyValueFlags::IsSet | EPropertyValueFlags::IsStruct)

FPropertyValueIterator::FPropertyValueIterator(
	FFieldClass* InPropertyClass,
	const UStruct* InStruct,
	const void* InStructValue,
	EPropertyValueIteratorFlags InRecursionFlags,
	EFieldIteratorFlags::DeprecatedPropertyFlags InDeprecatedPropertyFlags)
	: PropertyClass(InPropertyClass)
	, RecursionFlags(InRecursionFlags)
	, DeprecatedPropertyFlags(InDeprecatedPropertyFlags)
	, bSkipRecursionOnce(false)
	, bMatchAll(InPropertyClass == FProperty::StaticClass())
{
	FPropertyValueStackEntry Entry(InStructValue);
	FillStructProperties(InStruct, Entry);
	if (Entry.ValueArray.Num() > 0)
	{
		PropertyIteratorStack.Emplace(MoveTemp(Entry));

		while (NextValue(InRecursionFlags));
	}
}

FPropertyValueIterator::EPropertyValueFlags FPropertyValueIterator::GetPropertyValueFlags(const FProperty* Property) const
{
	EPropertyValueFlags Flags = EPropertyValueFlags::None;
	if (RecursionFlags == EPropertyValueIteratorFlags::FullRecursion)
	{
		uint64 CastFlags = Property->GetClass()->GetCastFlags();
		Flags = EPropertyValueFlags(  !!(CastFlags & CASTFIELD_FArrayProperty)    * uint32(EPropertyValueFlags::IsArray)
									| !!(CastFlags & CASTFIELD_FMapProperty)      * uint32(EPropertyValueFlags::IsMap)
									| !!(CastFlags & CASTFIELD_FSetProperty)      * uint32(EPropertyValueFlags::IsSet)
									| !!(CastFlags & CASTFIELD_FStructProperty)   * uint32(EPropertyValueFlags::IsStruct)
									| !!(CastFlags & CASTFIELD_FOptionalProperty) * uint32(EPropertyValueFlags::IsOptional));
	}
	if (bMatchAll || Property->IsA(PropertyClass))
	{
		Flags |= EPropertyValueFlags::IsMatch;
	}
	return Flags;
}

void FPropertyValueIterator::FillStructProperties(const UStruct* Struct, FPropertyValueStackEntry& Entry)
{
	if (Struct == TBaseStructure<FInstancedStruct>::Get())
	{
		const FInstancedStruct* InstancedStruct = reinterpret_cast<const FInstancedStruct*>(Entry.Owner);
		if (InstancedStruct->GetScriptStruct() && InstancedStruct->GetMemory())
		{
			Entry.Owner = InstancedStruct->GetMemory();
			Struct = InstancedStruct->GetScriptStruct();
		}
	}

	const void* Owner = Entry.Owner;
	FPropertyValueStackEntry::FValueArrayType& ValueArray = Entry.ValueArray;

	auto AddPropertyToValueArray = [this, Owner, &ValueArray](const FProperty* Property)
	{
		EPropertyValueFlags PropertyValueFlags = GetPropertyValueFlags(Property);
		if (PropertyValueFlags != EPropertyValueFlags::None)
		{
			int32 Num = Property->ArrayDim;
			ValueArray.Reserve(ValueArray.Num() + Num);
			for (int32 StaticIndex = 0; StaticIndex < Num; ++StaticIndex)
			{
				const void* PropertyValue = Property->ContainerPtrToValuePtr<void>(Owner, StaticIndex);
				ValueArray.Emplace(BasePairType(Property, PropertyValue), PropertyValueFlags);
			}
		}
	};

	if (PropertyClass->IsChildOf(FObjectPropertyBase::StaticClass()))
	{
		const bool bIncludeDeprecated = EnumHasAnyFlags((EFieldIterationFlags)DeprecatedPropertyFlags, EFieldIterationFlags::IncludeDeprecated);

		// Note: This includes properties that contain object references (e.g. array), along with any inherited reference properties.
		for (FProperty* RefProp = Struct->RefLink; RefProp; RefProp = RefProp->NextRef)
		{
			if (!bIncludeDeprecated && RefProp->HasAnyPropertyFlags(CPF_Deprecated))
			{
				continue;
			}

			AddPropertyToValueArray(RefProp);
		}
	}
	else
	{
		for (TFieldIterator<FProperty> It(Struct, EFieldIteratorFlags::IncludeSuper, DeprecatedPropertyFlags, EFieldIteratorFlags::ExcludeInterfaces); It; ++It)
		{
			AddPropertyToValueArray(*It);
		}
	}
}

FORCEINLINE_DEBUGGABLE bool FPropertyValueIterator::NextValue(EPropertyValueIteratorFlags InRecursionFlags)
{
	check(PropertyIteratorStack.Num() > 0)
	FPropertyValueStackEntry& Entry = PropertyIteratorStack.Last();

	// If we have pending values, deal with them
	if (Entry.NextValueIndex < Entry.ValueArray.Num())
	{
		const bool bIsPropertyMatchProcessed = Entry.ValueIndex == Entry.NextValueIndex;
		Entry.ValueIndex = Entry.NextValueIndex;
		Entry.NextValueIndex = Entry.ValueIndex + 1;

		const FProperty* Property = Entry.ValueArray[Entry.ValueIndex].Key.Key;
		const void* PropertyValue = Entry.ValueArray[Entry.ValueIndex].Key.Value;
		const EPropertyValueFlags PropertyValueFlags = Entry.ValueArray[Entry.ValueIndex].Value;
		check(PropertyValueFlags != EPropertyValueFlags::None);

		// Handle matching properties
		if (!bIsPropertyMatchProcessed && EnumHasAnyFlags(PropertyValueFlags, EPropertyValueFlags::IsMatch))
		{
			if (EnumHasAnyFlags(PropertyValueFlags, EPropertyValueFlags_ContainerMask))
			{
				// this match is also a container/struct, so recurse into it next time
				Entry.NextValueIndex = Entry.ValueIndex;
			}
			return false; // Break at this matching property
		}

		// Handle container properties
		check(EnumHasAnyFlags(PropertyValueFlags, EPropertyValueFlags_ContainerMask));
		if (InRecursionFlags == EPropertyValueIteratorFlags::FullRecursion)
		{
			FPropertyValueStackEntry NewEntry(PropertyValue);
			
			if (EnumHasAnyFlags(PropertyValueFlags, EPropertyValueFlags::IsOptional))
			{
				const FOptionalProperty* OptionalProperty = CastFieldChecked<FOptionalProperty>(Property);
				const FProperty* InnerProperty = OptionalProperty->GetValueProperty();
				EPropertyValueFlags InnerFlags = GetPropertyValueFlags(InnerProperty);
				if (InnerFlags != EPropertyValueFlags::None)
				{
					if (const void* InnerValue = OptionalProperty->GetValuePointerForReadIfSet(PropertyValue))
					{
						NewEntry.ValueArray.Emplace(BasePairType(InnerProperty, InnerValue), InnerFlags);
					}
				}
			}
			else if (EnumHasAnyFlags(PropertyValueFlags, EPropertyValueFlags::IsArray))
			{
				const FArrayProperty* ArrayProperty = CastFieldChecked<FArrayProperty>(Property);
				const FProperty* InnerProperty = ArrayProperty->Inner;
				EPropertyValueFlags InnerFlags = GetPropertyValueFlags(InnerProperty);
				if (InnerFlags != EPropertyValueFlags::None)
				{
					FScriptArrayHelper Helper(ArrayProperty, PropertyValue);
					const int32 Num = Helper.Num();
					NewEntry.ValueArray.Reserve(Num);
					for (int32 DynamicIndex = 0; DynamicIndex < Num; ++DynamicIndex)
					{
						NewEntry.ValueArray.Emplace(
							BasePairType(InnerProperty, Helper.GetRawPtr(DynamicIndex)), InnerFlags);
					}
				}
			}
			else if (EnumHasAnyFlags(PropertyValueFlags, EPropertyValueFlags::IsMap))
			{
				const FMapProperty* MapProperty = CastFieldChecked<FMapProperty>(Property);
				const FProperty* KeyProperty = MapProperty->KeyProp;
				const FProperty* ValueProperty = MapProperty->ValueProp;
				EPropertyValueFlags KeyFlags = GetPropertyValueFlags(KeyProperty);
				EPropertyValueFlags ValueFlags = GetPropertyValueFlags(ValueProperty);
				if ((KeyFlags | ValueFlags) != EPropertyValueFlags::None)
				{
					FScriptMapHelper Helper(MapProperty, PropertyValue);
					for (FScriptMapHelper::FIterator It(Helper); It; ++It)
					{
						if (KeyFlags != EPropertyValueFlags::None)
						{
							NewEntry.ValueArray.Emplace(BasePairType(KeyProperty, Helper.GetKeyPtr(It)), KeyFlags);
						}
						if (ValueFlags != EPropertyValueFlags::None)
						{
							NewEntry.ValueArray.Emplace(BasePairType(ValueProperty, Helper.GetValuePtr(It)), ValueFlags);
						}
					}
				}
			}
			else if (EnumHasAnyFlags(PropertyValueFlags, EPropertyValueFlags::IsSet))
			{
				const FSetProperty* SetProperty = CastFieldChecked<FSetProperty>(Property);
				const FProperty* InnerProperty = SetProperty->ElementProp;
				EPropertyValueFlags InnerFlags = GetPropertyValueFlags(InnerProperty);
				if (InnerFlags != EPropertyValueFlags::None)
				{
					FScriptSetHelper Helper(SetProperty, PropertyValue);
					for (FScriptSetHelper::FIterator It(Helper); It; ++It)
					{
						NewEntry.ValueArray.Emplace(BasePairType(InnerProperty, Helper.GetElementPtr(It)), InnerFlags);
					}
				}
			}
			else if (EnumHasAnyFlags(PropertyValueFlags, EPropertyValueFlags::IsStruct))
			{
				const FStructProperty* StructProperty = CastFieldChecked<FStructProperty>(Property);
				FillStructProperties(StructProperty->Struct, NewEntry);
			}
			if (NewEntry.ValueArray.Num() > 0)
			{
				PropertyIteratorStack.Emplace(MoveTemp(NewEntry));
				return true; // NextValue should be called again to move to the top of the stack
			}
		}
	}

	if (Entry.NextValueIndex == Entry.ValueArray.Num())
	{
		PropertyIteratorStack.Pop();
	}

	// NextValue should be called again to continue iteration
	return PropertyIteratorStack.Num() > 0;
}

void FPropertyValueIterator::IterateToNext()
{
	if (bSkipRecursionOnce)
	{
		bSkipRecursionOnce = false;
		
		if (!NextValue(EPropertyValueIteratorFlags::NoRecursion))
		{
			return;
		}
	}

	EPropertyValueIteratorFlags LocalRecursionFlags = RecursionFlags;	
	while (NextValue(LocalRecursionFlags));
}

void FPropertyValueIterator::GetPropertyChain(TArray<const FProperty*>& PropertyChain) const
{
	PropertyChain.Reserve(PropertyIteratorStack.Num());
	// Iterate over struct/container property stack, starting at the inner most property
	for (int32 StackIndex = PropertyIteratorStack.Num() - 1; StackIndex >= 0; StackIndex--)
	{
		const FPropertyValueStackEntry& Entry = PropertyIteratorStack[StackIndex];

		// Index should always be valid
		const FProperty* Property = Entry.ValueArray[Entry.ValueIndex].Key.Key;
		PropertyChain.Add(Property);
	}
}

namespace UE::CoreUObject::Private
{
	/**
	 * Return the map key as text, such as "(Number=3)" for a struct key or
	 * "/Script/Engine.StaticMesh'/Game/Meshes/SM_Rock.SM_Rock'" for a mesh key
	 */
	FString GetKeyExportText(const FProperty* KeyProperty, const void* Key)
	{
		FString KeyText;
		KeyProperty->ExportTextItem_Direct(KeyText, Key, /*DefaultValue=*/ nullptr, /*Parent=*/ nullptr, PPF_None);
		return KeyText;
	}

#if WITH_EDITORONLY_DATA
	/** Return the name of Object to show to the user: the label of an actor in the editor, else the object name */
	FString GetObjectDisplayName(const UObject* Object)
	{
		// The editor binds this delegate to IAssetTools::GetUserFacingName: the label of an actor, or of the owner
		// actor of a component, else the object name
		const FUObjectToken::FOnGetDisplayName& GetDisplayName = FUObjectToken::DefaultOnGetObjectDisplayName();
		if (Object && GetDisplayName.IsBound())
		{
			return GetDisplayName.Execute(Object, /*bFullPath=*/ false).ToString();
		}
		return GetNameSafe(Object);
	}

	/** Return the name of the object at SoftObjectPath to show to the user, without loading it */
	FString GetSoftObjectDisplayName(const FSoftObjectPath& SoftObjectPath)
	{
		if (SoftObjectPath.IsNull())
		{
			return GetObjectDisplayName(/*Object=*/ nullptr);
		}
		if (const UObject* Object = SoftObjectPath.ResolveObject())
		{
			return GetObjectDisplayName(Object);
		}

		// The last name of "PersistentLevel.StaticMeshActor_3" is the name of the sub-object
		const FString SubPath = SoftObjectPath.GetSubPathString();
		int32 DotIndex = INDEX_NONE;
		if (SubPath.FindLastChar(TEXT('.'), DotIndex))
		{
			return SubPath.RightChop(DotIndex + 1);
		}
		return SubPath.IsEmpty() ? SoftObjectPath.GetAssetName() : SubPath;
	}

	/** Return the map key as text to show to the user: the name of an object key, else GetKeyExportText */
	FString GetKeyDisplayText(const FProperty* KeyProperty, const void* Key)
	{
		// FSoftObjectProperty derives from FObjectPropertyBase, but GetObjectPropertyValue returns null for an object
		// which is not loaded
		if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(KeyProperty))
		{
			return GetSoftObjectDisplayName(SoftObjectProperty->GetPropertyValue(Key).ToSoftObjectPath());
		}
		if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(KeyProperty))
		{
			return GetObjectDisplayName(ObjectProperty->GetObjectPropertyValue(Key));
		}
		if (const FStructProperty* StructProperty = CastField<FStructProperty>(KeyProperty);
			StructProperty && StructProperty->Struct->IsChildOf(TBaseStructure<FSoftObjectPath>::Get()))
		{
			return GetSoftObjectDisplayName(*static_cast<const FSoftObjectPath*>(Key));
		}
		return GetKeyExportText(KeyProperty, Key);
	}
#endif // WITH_EDITORONLY_DATA
}

FString FPropertyValueIterator::GetPropertyPathDebugString() const
{
	return GetPropertyPath(
		[](const FProperty* Property)
		{
			return Property->GetAuthoredName();
		},
		&UE::CoreUObject::Private::GetKeyExportText);
}

#if WITH_EDITORONLY_DATA
FString FPropertyValueIterator::GetPropertyPathDisplayString() const
{
	return GetPropertyPath(
		[](const FProperty* Property)
		{
			return Property->GetDisplayNameText().ToString();
		},
		&UE::CoreUObject::Private::GetKeyDisplayText);
}
#endif // WITH_EDITORONLY_DATA

FString FPropertyValueIterator::GetPropertyPath(
	TFunctionRef<FString(const FProperty*)> GetPropertyName,
	TFunctionRef<FString(const FProperty* KeyProperty, const void* Key)> GetKeyText) const
{
	TStringBuilder<FName::StringBufferSize> PropertyPath;

	bool bSkipPropertyName = false;

	for (int32 StackIndex = 0; StackIndex < PropertyIteratorStack.Num(); StackIndex++)
	{
		const FPropertyValueStackEntry& Entry = PropertyIteratorStack[StackIndex];

		// Index should always be valid
		const BasePairType& PropertyAndValue = Entry.ValueArray[Entry.ValueIndex].Key;
		const FProperty* Property = PropertyAndValue.Key;
		const void* ValuePtr = PropertyAndValue.Value;

		if (!bSkipPropertyName)
		{
			PropertyPath.Append(GetPropertyName(Property));

			// The stack holds no index for a fixed size array, so we get the index from ValuePtr
			if (Property->ArrayDim > 1)
			{
				const uint8* const FirstValuePtr = static_cast<const uint8*>(Property->ContainerPtrToValuePtr<void>(Entry.Owner, /*ArrayIndex=*/ 0));
				const int32 StaticIndex = static_cast<int32>((static_cast<const uint8*>(ValuePtr) - FirstValuePtr) / Property->GetElementSize());
				PropertyPath.Appendf(TEXT("[%d]"), StaticIndex);
			}
		}
		bSkipPropertyName = false;

		const int32 NextStackIndex = StackIndex + 1;

		if (NextStackIndex < PropertyIteratorStack.Num())
		{
			if (CastField<FOptionalProperty>(Property))
			{
				PropertyPath.Append(TEXT("?"));
				bSkipPropertyName = true;
			}
			else if (CastField<FArrayProperty>(Property))
			{
				const FPropertyValueStackEntry& NextEntry = PropertyIteratorStack[StackIndex+1];
			
				PropertyPath.Append(TEXT("["));
				PropertyPath.Appendf(TEXT("%d"), NextEntry.ValueIndex);
				PropertyPath.Append(TEXT("]"));

				bSkipPropertyName = true;
			}
			else if (CastField<FSetProperty>(Property))
			{
				const FPropertyValueStackEntry& NextEntry = PropertyIteratorStack[StackIndex+1];

				PropertyPath.Append(TEXT("["));
				PropertyPath.Appendf(TEXT("%d"), NextEntry.ValueIndex);
				PropertyPath.Append(TEXT("]"));

				bSkipPropertyName = true;
			}
			else if (const FMapProperty* MapProperty = CastField<FMapProperty>(Property))
			{
				const FPropertyValueStackEntry& NextEntry = PropertyIteratorStack[StackIndex+1];

				const FProperty* NextProperty = NextEntry.GetPropertyValue().Key;
				const void* NextValuePtr = NextEntry.GetPropertyValue().Value;

				const FProperty* KeyProperty = MapProperty->GetKeyProperty();
				const FProperty* ValueProperty = MapProperty->GetValueProperty();
				const bool bIsMapKey = NextProperty == KeyProperty;
				check(bIsMapKey || NextProperty == ValueProperty);

				const void* KeyPtr = bIsMapKey
					? NextValuePtr
					: static_cast<const uint8*>(NextValuePtr) - ValueProperty->GetOffset_ForInternal() + KeyProperty->GetOffset_ForInternal();

				PropertyPath.Append(TEXT("["));
				PropertyPath.Append(GetKeyText(KeyProperty, KeyPtr));
				PropertyPath.Append(TEXT("]"));

				// We write ".Key" for a key and no name for a value, as C++ and BP name the key and value properties
				// differently: (MyMap_Key, MyMap) in C++ and (MyMap, MyMap_Value) in BP
				if (bIsMapKey)
				{
					PropertyPath.Append(TEXT(".Key"));
				}

				bSkipPropertyName = true;
			}

			if (!bSkipPropertyName)
			{
				PropertyPath.Append(TEXT("."));
			}
		}
	}

	return PropertyPath.ToString();
}

//////////////////////////////////////////////////////////////////////////
// FPropertyChangeEventContainerKey

FPropertyChangeEventContainerKey::FPropertyChangeEventContainerKey(const FProperty* Property)
{
	auto AsContainerProperty = [](const FProperty* Property)->const FProperty*
	{
		return Property && (Property->IsA<FArrayProperty>() || Property->IsA<FSetProperty>() || Property->IsA<FMapProperty>() || Property->IsA<FOptionalProperty>()) ? Property : nullptr;
	};

	check(Property);
	// legacy code expects non-container properties to create valid keys so they can be inserted in the event map with INDEX_NONE as the index.
	// prioritize container properties though by checking if the owner is a container and using that instead.
	const FProperty* ContainerProperty = AsContainerProperty(Property);
	if (!ContainerProperty)
	{
		ContainerProperty = AsContainerProperty(Property->GetOwner<FProperty>());
	}
	if (ContainerProperty)
	{
		Property = ContainerProperty;
	}

	UE::FPropertyTypeNameBuilder Builder;
	Property->SaveTypeName(Builder);

	// "Name|Type", built directly: FString::Format parses its pattern on every call and this runs for every property event
	TStringBuilder<256> KeyBuilder;
	KeyBuilder << Property->GetFName() << TEXT('|') << Builder.Build();
	Key = KeyBuilder.ToView();
}

FPropertyChangeEventContainerKey::FPropertyChangeEventContainerKey(const FString& ContainerName, const UE::FPropertyTypeName& ContainerType)
{
	TStringBuilder<256> KeyBuilder;
	KeyBuilder << ContainerName << TEXT('|') << ContainerType;
	Key = KeyBuilder.ToView();
}

FStringView FPropertyChangeEventContainerKey::GetContainerName() const
{
	int32 DelimiterIndex = INDEX_NONE;
	if (Key.FindChar('|', DelimiterIndex))
	{
		return FStringView(*Key, DelimiterIndex);
	}
	return Key;
}

FStringView FPropertyChangeEventContainerKey::GetContainerType() const
{
	int32 DelimiterIndex = INDEX_NONE;
	if (Key.FindChar('|', DelimiterIndex))
	{
		return FStringView(*Key + DelimiterIndex + 1);
	}
	return FStringView();
}


//////////////////////////////////////////////////////////////////////////
// FPropertyChangedEvent

FPropertyChangedEvent::FPropertyChangedEvent(FProperty* InProperty, EPropertyChangeType::Type InChangeType, TArrayView<const UObject* const> InTopLevelObjects)
	: Property(InProperty)
	, MemberProperty(InProperty)
	, ChangeType(InChangeType)
	, ObjectIteratorIndex(INDEX_NONE)
	, ArrayIndicesPerObject()
	, bLegacyStringIndices(false)
	, bFilterChangedInstances(false)
	, TopLevelObjects(InTopLevelObjects)
{
}

void FPropertyChangedEvent::SetActiveMemberProperty(FProperty* InActiveMemberProperty)
{
	MemberProperty = InActiveMemberProperty;
}

void FPropertyChangedEvent::SetArrayIndexPerObject(TArrayView<const TMap<FPropertyChangeEventContainerKey, int32>> InArrayIndices)
{
	ArrayIndicesPerObject = InArrayIndices;
	bLegacyStringIndices = false;
}

// Until the deprecated FString-keyed API is removed, the two GetArrayIndicesPerObject overloads
// alias the union's inactive member when the caller used the mismatched setter. FPropertyChangeEventContainerKey
// wraps a single FString with hashing and equality that delegate to it, so the only thing required for the
// aliasing to be safe is for the TPair layouts to match.
static_assert(sizeof(TPair<FString, int32>) == sizeof(TPair<FPropertyChangeEventContainerKey, int32>),
	"TPair<FString, int32> and TPair<FPropertyChangeEventContainerKey, int32> must have the same size so that "
	"FPropertyChangedEvent::GetArrayIndicesPerObject can alias one TMap as the other. Remove this and the "
	"aliasing fallback once the deprecated FString-keyed API is gone.");

PRAGMA_DISABLE_DEPRECATION_WARNINGS
bool FPropertyChangedEvent::GetArrayIndicesPerObject(int32 InObjectIteratorIndex, TMap<FString, int32>& OutArrayIndicesPerObject) const
{
	ensureMsgf(bLegacyStringIndices, TEXT("SetArrayIndexPerObject was called with the new FPropertyChangeEventContainerKey overload. Use matching getters/setters."));
	// Read through LegacyStringArrayIndices regardless of which union member is active: both views share storage,
	// and the static_assert above guarantees the TMap element layouts are interchangeable.
	if (LegacyStringArrayIndices.IsValidIndex(InObjectIteratorIndex))
	{
		OutArrayIndicesPerObject = LegacyStringArrayIndices[InObjectIteratorIndex];
		return true;
	}
	return false;
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

bool FPropertyChangedEvent::GetArrayIndicesPerObject(int32 InObjectIteratorIndex, TMap<FPropertyChangeEventContainerKey, int32>& OutArrayIndicesPerObject) const
{
	if (ArrayIndicesPerObject.IsValidIndex(InObjectIteratorIndex))
	{
		OutArrayIndicesPerObject = ArrayIndicesPerObject[InObjectIteratorIndex];
		return true;
	}
	return false;
}

int32 FPropertyChangedEvent::GetArrayIndex(const FPropertyChangeEventContainerKey& Key) const
{
	//default to unknown index
	int32 Retval = -1;
	if (!bLegacyStringIndices)
	{
		if (ArrayIndicesPerObject.IsValidIndex(ObjectIteratorIndex))
		{
			if (const int32* FoundByFullKey = ArrayIndicesPerObject[ObjectIteratorIndex].Find(Key))
			{
				Retval = *FoundByFullKey;
			}
			else if (const int32* FoundByContainerName = ArrayIndicesPerObject[ObjectIteratorIndex].Find(Key.GetContainerName()))
			{
				// the map keys may not have container types. try to find the key by only the name
				Retval = *FoundByContainerName;
			}
			else if (Key.GetContainerType().IsEmpty())
			{
				UE_LOGF(LogType, Warning, "FPropertyChangedEvent::GetArrayIndex was called using a key without a container type. This is both slow and bug prone. Pass an FProperty* instead.")
				// the map keys may have container types but the provided key doens't have a type. linear search for one matching the name
				for (const TPair<FPropertyChangeEventContainerKey, int32>& Element : ArrayIndicesPerObject[ObjectIteratorIndex])
				{
					if (Element.Key.GetContainerName() == Key.GetContainerName())
					{
						return Element.Value;
					}
				}
			}
		}
	}
	else if (LegacyStringArrayIndices.IsValidIndex(ObjectIteratorIndex))
	{
		// Deprecated setter path: keys are plain property names with no type info
		if (const int32* Found = LegacyStringArrayIndices[ObjectIteratorIndex].Find(FString(Key.GetContainerName())))
		{
			Retval = *Found;
		}
	}
	return Retval;
}

bool FPropertyChangedEvent::HasArchetypeInstanceChanged(UObject* InInstance) const
{
	return !bFilterChangedInstances || InstancesChanged.Contains(InInstance);
}

int32 FPropertyChangedEvent::GetNumObjectsBeingEdited() const
{
	return TopLevelObjects.Num();
}

const UObject* FPropertyChangedEvent::GetObjectBeingEdited(int32 Index) const
{
	return TopLevelObjects[Index];
}

FName FPropertyChangedEvent::GetPropertyName() const
{
	return (Property != nullptr) ? Property->GetFName() : NAME_None;
}

FName FPropertyChangedEvent::GetMemberPropertyName() const
{
	return (MemberProperty != nullptr) ? MemberProperty->GetFName() : NAME_None;
}
