// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"

#if WITH_EDITORONLY_DATA

#include "Misc/StringBuilder.h"
#include "Component.h"
#include "Entity.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsPrivate.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/UnrealType.h"
#include "Algo/AnyOf.h"
#include "Algo/Reverse.h"
#include "Assets/AssetTypes.h"
#include "Memory/MemoryView.h"
#include "Serialization/CustomVersion.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectKey.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "Algo/Sort.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "MetaData/Record/EntityMetaDataComponentLevelPrivate.h"

const FSoftClassPath* FEntityMetaDataExportClasses::FindComponentClass(FName InComponentName) const
{
	return ClassesByExportKey.Find(MakeExportKey({ InComponentName }));
}

const FSoftClassPath* FEntityMetaDataExportClasses::FindSubObjectExportClass(FName InComponentName, TConstArrayView<FName> InSubObjectNameChain) const
{
	if (InSubObjectNameChain.IsEmpty())
	{
		return nullptr;
	}
	TArray<FName, TInlineAllocator<8>> Names;
	Names.Add(InComponentName);
	Names.Append(InSubObjectNameChain);
	return ClassesByExportKey.Find(MakeExportKey(Names));
}

FString FEntityMetaDataExportClasses::MakeExportKey(TConstArrayView<FName> InNamesOutermostFirst)
{
	TStringBuilder<256> Path;
	for (const FName Name : InNamesOutermostFirst)
	{
		if (Path.Len() > 0)
		{
			Path << TEXT('.');
		}
		Path << Name;
	}
	return FString(Path.ToView());
}

const FEntityMetaDataComposedComponent* FEntityMetaDataComposedRecord::FindComponentOfKeyType(const UClass& InKeyClass) const
{
	using namespace UE::EntityMetaData;
	if (const UClass* KeyType = RecordLoadingRules::GetComponentKeyClass(&InKeyClass))
	{
		for (const TPair<FName, FEntityMetaDataComposedComponent>& Pair : Components)
		{
			if (RecordLoadingRules::GetComponentKeyClass(Pair.Value.Class) == KeyType)
			{
				return &Pair.Value;
			}
		}
	}
	return nullptr;
}

bool FEntityMetaDataComposedComponent::HasUnrecordedSavedValue(FStringView InPropertyPath) const
{
	return UnrecordedSavedValuesOfAllLevels.Contains(UE::EntityMetaData::Generated::HashPropertyPath(InPropertyPath));
}

bool FEntityMetaDataComposedComponent::IsUnrecordedValueSet(const UClass& InBaseClass, FName InPropertyName) const
{
	// A level saved a value for the property: listed under the property's own path, as the writer hashes it (AddUnrecordedSavedValues)
	if (HasUnrecordedSavedValue(InPropertyName.ToString()))
	{
		return true;
	}

	// Or a level saved it under a previous name of the property, from before a property redirect renamed it: its list holds the hash of the
	// old name, and loading still reads that value into the property (as CollectStaleFields follows old names, GetRecordedPathsByHash). The
	// redirects are those of the component's class and its supers, as loading looks them up for the component
	const UClass& RedirectsClass = Class != nullptr && Class->IsChildOf(&InBaseClass) ? *Class : InBaseClass;
	for (const FName PreviousName : UE::EntityMetaData::Generated::Private::FindPreviousLoadingNames(RedirectsClass, InPropertyName))
	{
		if (HasUnrecordedSavedValue(PreviousName.ToString()))
		{
			return true;
		}
	}

	// Or the component's class, a subclass of InBaseClass, sets the property on its defaults, which no level saves
	const FProperty* Property = InBaseClass.FindPropertyByName(InPropertyName);
	return Property != nullptr && Class != nullptr && Class != &InBaseClass && Class->IsChildOf(&InBaseClass) && !Property->Identical_InContainer(Class->GetDefaultObject(), InBaseClass.GetDefaultObject());
}

const void* FEntityMetaDataComposedComponent::FindPayloadValue(FName InVerseName, const FProperty** OutField) const
{
	const UScriptStruct* PayloadStruct = Payload.GetScriptStruct();
	if (PayloadStruct == nullptr)
	{
		return nullptr;
	}

	// The payload's fields are named after the component's properties (Verse mangling and an accessor's backing suffix included);
	// GetVerseNameOfRecordKey decodes a field's name to the Verse name of the property it holds
	const FProperty* Field = nullptr;
	for (TFieldIterator<FProperty> It(PayloadStruct); It; ++It)
	{
		// Case-sensitive: two Verse fields may differ only by case (UE::EntityMetaData::Rules::TVerseNameKeyFuncs)
		if (UE::EntityMetaData::Rules::GetVerseNameOfRecordKey(It->GetFName()).IsEqual(InVerseName, ENameCase::CaseSensitive))
		{
			Field = *It;
			break;
		}
	}
	if (Field == nullptr)
	{
		return nullptr;
	}
	if (OutField != nullptr)
	{
		*OutField = Field;
	}
	return Field->ContainerPtrToValuePtr<void>(Payload.GetMemory());
}

const void* FEntityMetaDataComposedComponent::FindSubObjectValue(const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const UScriptStruct** OutType) const
{
	const UScriptStruct* PayloadStruct = Payload.GetScriptStruct();
	if (PayloadStruct == nullptr)
	{
		return nullptr;
	}
	// A subobject's value is the struct field named after its whole path segment ("Details[D0]" for an array element); a subobject the
	// rules do not record has no field
	const UScriptStruct* Type = nullptr;
	const void* Value = UE::EntityMetaData::Record::Private::FindValueAtPath(*PayloadStruct, Payload.GetMemory(), InSubObjectPropertyPath, Type);
	// The empty path names the component, not a subobject: FindValueAtPath gives the payload itself, the only value of the payload's own type
	// (a struct never holds a field of its own type)
	if (Value == nullptr || Type == nullptr || Type == PayloadStruct)
	{
		return nullptr;
	}
	if (OutType != nullptr)
	{
		*OutType = Type;
	}
	return Value;
}

const UClass* FEntityMetaDataComposedComponent::FindSubObjectClass(const FEntityMetaDataRecordPath& InSubObjectPropertyPath) const
{
	const FEntityMetaDataComponentHeader* DecodedHeader = Header.GetPtrOrNull();
	return DecodedHeader != nullptr ? DecodedHeader->FindSubObjectClass(InSubObjectPropertyPath) : nullptr;
}

bool FEntityMetaDataComposedComponent::GetSubObjectElements(const FEntityMetaDataRecordPath& InArrayPropertyPath, TArray<FName>& OutElements) const
{
	OutElements.Reset();
	// An array field is a field, not an element: its last segment has no element name
	if (InArrayPropertyPath.IsEmpty() || InArrayPropertyPath.GetLast().IsElement())
	{
		return false;
	}
	const FEntityMetaDataRecordPath Owner = InArrayPropertyPath.GetParent();
	const FName Field = InArrayPropertyPath.GetLast().Field;
	const UScriptStruct* OwnerType = Payload.GetScriptStruct();
	const void* OwnerValue = Payload.GetMemory();
	if (!Owner.IsEmpty())
	{
		OwnerValue = FindSubObjectValue(Owner, &OwnerType);
	}
	// The list is the array field of the owner's value, of names
	const FArrayProperty* List = OwnerType != nullptr && OwnerValue != nullptr ? CastField<FArrayProperty>(OwnerType->FindPropertyByName(Field)) : nullptr;
	if (List == nullptr || CastField<FNameProperty>(List->Inner) == nullptr)
	{
		return false;
	}
	OutElements = *List->ContainerPtrToValuePtr<TArray<FName>>(OwnerValue);
	return true;
}

bool FEntityMetaDataComponentHeader::AreSubObjectClassesInMemory() const
{
	for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : SubObjects)
	{
		if (FindSubObjectClass(Pair.Key) == nullptr)
		{
			const FSoftClassPath* ClassPath = FindSubObjectClassPath(Pair.Key);
			UE_LOGF(LogEntity, Verbose, "Entity metadata: class '%ls' of subobject '%ls' is not in memory.", ClassPath != nullptr ? *ClassPath->ToString() : TEXT(""), *Pair.Key.ToString());
			return false;
		}
	}
	return true;
}

const FSoftClassPath* FEntityMetaDataComponentHeader::FindSubObjectClassPath(const FEntityMetaDataRecordPath& InSubObjectPropertyPath) const
{
	// SubObjectClasses never holds a path SubObjects lacks:
	//   - every edit of the two maps (capture, DecodeComponentLevel, RedirectSubObjectPropertyPaths, RemoveUnlistedElements) adds a class only
	//     for an entry of SubObjects, and removes it with its entry.
	// The reverse has a window:
	//   - in DecodeComponentLevel, from reading the level's header delta to the end of ResolveOwnEntrySubObjects, the level's own entries have
	//     no class yet;
	//   - so a lookup there (ResolveOwnEntrySubObjects asks for the classes of owners it already filled) finds null for an entry without one.
	const FSoftClassPath* ClassPath = SubObjectClasses.Find(InSubObjectPropertyPath);
	checkSlow(ClassPath == nullptr || SubObjects.Contains(InSubObjectPropertyPath));
	return ClassPath;
}

const UClass* FEntityMetaDataComponentHeader::FindSubObjectClass(const FEntityMetaDataRecordPath& InSubObjectPropertyPath) const
{
	const FSoftClassPath* ClassPath = FindSubObjectClassPath(InSubObjectPropertyPath);
	return ClassPath != nullptr ? UE::EntityMetaData::Generated::FindClassOfPath(*ClassPath) : nullptr;
}

bool FEntityMetaDataComponentHeader::HasClassOfEveryEntry() const
{
	if (SubObjectClasses.Num() != SubObjects.Num())
	{
		return false;
	}
	for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : SubObjects)
	{
		if (!SubObjectClasses.Contains(Pair.Key))
		{
			return false;
		}
	}
	return true;
}

namespace UE::EntityMetaData
{

void Record::CollectLiveExportClasses(const FPackageStructuredMetadataContext& InSaveContext, const verse::entity& InEntity, FEntityMetaDataExportClasses& Out)
{
	TArray<TNonNullPtr<verse::component>> Components;
	InEntity.GetComponents(Components);
	for (TNonNullPtr<verse::component> Component : Components)
	{
		CollectLiveExportClasses(InSaveContext, *Component, Out);
	}
}

FTopLevelAssetPath Record::GetExportClassPathOnLoad(const FTopLevelAssetPath& InClassPath, bool& bOutDropped)
{
	return RecordLoadingRules::GetExportClassPathOnLoad(InClassPath, bOutDropped);
}

bool Record::FindExportRenameOnLoad(const FTopLevelAssetPath& InClassPath, FName InObjectName, FName& OutNewName)
{
	return RecordLoadingRules::FindExportRenameOnLoad(InClassPath, InObjectName, OutNewName);
}

void Record::CollectLiveExportClasses(const FPackageStructuredMetadataContext& InSaveContext, const verse::component& InComponent, FEntityMetaDataExportClasses& Out)
{
	const UPackage* Package = InComponent.GetPackage();
	if (!RecordLoadingRules::IsSaved(InSaveContext, InComponent))
	{
		return;
	}
	Out.ClassesByExportKey.Add(FEntityMetaDataExportClasses::MakeExportKey({ InComponent.GetFName() }), FSoftClassPath(InComponent.GetClass()));
	ForEachObjectWithOuter(&InComponent, [&InSaveContext, &Out, &InComponent, Package](UObject* Object)
	{
		// Every subobject of the component that its package saves (a record lists only some of them)
		if (Object->GetPackage() != Package || !RecordLoadingRules::IsSaved(InSaveContext, *Object))
		{
			return;
		}
		TArray<FName, TInlineAllocator<8>> Names;
		for (const UObject* Current = Object; Current != nullptr && Current != &InComponent; Current = Current->GetOuter())
		{
			Names.Add(Current->GetFName());
		}
		Names.Add(InComponent.GetFName());
		Algo::Reverse(Names);
		Out.ClassesByExportKey.Add(FEntityMetaDataExportClasses::MakeExportKey(Names), FSoftClassPath(Object->GetClass()));
	}, EGetObjectsFlags::IncludeNestedObjects, RF_NoFlags, EInternalObjectFlags::Garbage);
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
