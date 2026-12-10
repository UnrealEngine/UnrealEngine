// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/Record/EntityMetaDataComponentLevel.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "Algo/Sort.h"

#if WITH_EDITORONLY_DATA

#include "Misc/CoreDelegates.h"
#include "Misc/StringBuilder.h"
#include "Component.h"
#include "Entity.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsPrivate.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/UnrealType.h"
#include "Algo/AnyOf.h"
#include "Algo/Reverse.h"
#include "Assets/AssetTypes.h"
#include "Memory/MemoryView.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ArchiveProxy.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "Templates/UniquePtr.h"
#include "UObject/CoreRedirects.h"
#include "UObject/ObjectKey.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectHash.h"
#include "VerseString.h"
#include "MetaData/Record/EntityMetaDataComponentLevelPrivate.h"
#include "MetaData/Record/EntityMetaDataAssetPaths.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidationPrivate.h"
#include "MetaData/Write/EntityMetaDataCaptureComponentLevelPrivate.h"

namespace UE::EntityMetaData
{

using Record::Private::CopyFieldValue;
using Record::Private::GetArrayElements;
using Record::Private::GetElementListName;

bool Record::Private::ConvertComponentLevelToClass(const UClass& InComponentClass, const FEntityMetaDataComponentHeader* InParentHeader, const FInstancedStruct& InParentPayload, FComponentLevel& OutComponentLevel)
{
	if (InParentHeader == nullptr)
	{
		return false;
	}
	OutComponentLevel = FComponentLevel();
	OutComponentLevel.Header = *InParentHeader;
	return ConvertPayload(InComponentClass, InParentHeader, InParentPayload, OutComponentLevel.Header.GetPtrOrNull(), OutComponentLevel.Payload);
}

void Record::Private::MarkModified(FOverriddenPropertyNode& InOutParent)
{
	if (InOutParent.GetOperation() == EOverriddenPropertyOperation::None)
	{
		InOutParent.SetOperation(EOverriddenPropertyOperation::Modified);
	}
}

FOverriddenPropertyNode& Record::Private::FindOrAddChild(const FOverriddenPropertyNodeID& InID, FOverriddenPropertyNode& InOutParent, FOverriddenPropertySet& OutSet)
{
	MarkModified(InOutParent);
	if (FOverriddenPropertyNode* Found = InOutParent.FindNode(InID))
	{
		return *Found;
	}
	return *OutSet.RestoreSubPropertyOperation(EOverriddenPropertyOperation::None, InOutParent, InID);
}

/**
 * The asset path a Verse asset wrapper is captured with.
 *   - bInSavedObject (a level object its package saves): the AssetForEditor the save writes, like any property; what the level does not
 *     save comes from the parent level on read, and a material saved with none gets its class's MaterialPath on read
 *     (RecordLoadingRules::ApplyMaterialPathFallback).
 *   - Otherwise (a CDO or its subobject, never loaded from a package, the archetype of what a level creates): the in-memory path
 *     (GetEffectiveAssetPath, class MaterialPath included).
 *
 * @todo_sg_metadata Per-subobject-class record rules are to replace this UVerseAssetPtr branch, so that the generic record code names no
 * subobject class.
 */
static FSoftObjectPath GetCapturedAssetPath(const UVerseAssetPtr& InAsset, bool bInSavedObject)
{
	if (!bInSavedObject)
	{
		return Record::GetEffectiveAssetPath(&InAsset);
	}
	return InAsset.GetSoftObjectPath();
}

void Record::Private::CopyFieldValue(const UObject& InSourceObject, const FProperty& InSourceProperty, const FProperty& InGeneratedField, bool bInSavedObject, void* InOutGeneratedValue)
{
	void* Destination = InGeneratedField.ContainerPtrToValuePtr<void>(InOutGeneratedValue);
	const FSoftObjectProperty* SoftField = CastField<FSoftObjectProperty>(&InGeneratedField);
	if (SoftField != nullptr && Generated::Private::IsAssetPathField(*InSourceObject.GetClass(), InGeneratedField))
	{
		SoftField->SetPropertyValue(Destination, FSoftObjectPtr(GetCapturedAssetPath(*CastChecked<UVerseAssetPtr>(&InSourceObject), bInSavedObject)));
	}
	else
	{
		InGeneratedField.CopyCompleteValue(Destination, InSourceProperty.ContainerPtrToValuePtr<void>(&InSourceObject));
	}
}

TArray<const UObject*> Record::Private::GetArrayElements(const UObject& InObject, const FArrayProperty& InArray)
{
	TArray<const UObject*> Elements;
	const FObjectProperty* Inner = CastField<FObjectProperty>(InArray.Inner);
	if (Inner == nullptr)
	{
		return Elements;
	}
	FScriptArrayHelper Helper(&InArray, InArray.ContainerPtrToValuePtr<void>(&InObject));
	for (int32 Index = 0; Index < Helper.Num(); ++Index)
	{
		Elements.Add(Inner->GetObjectPropertyValue(Helper.GetRawPtr(Index)));
	}
	return Elements;
}

/**
 * The object loading instances InOwner's subobjects under (see IsElementSubObject): the first component in InOwner's outer chain, InOwner
 * included; with none, the outermost object under the package.
 */
static const UObject& FindInstancingRoot(const UObject& InOwner)
{
	const UObject* Root = &InOwner;
	for (const UObject* Current = &InOwner; Current != nullptr && !Current->IsA<UPackage>(); Current = Current->GetOuter())
	{
		Root = Current;
		if (Current->IsA<verse::component>())
		{
			break;
		}
	}
	return *Root;
}

bool Record::Private::IsElementSubObject(const UObject& InOwner, const UObject* InElement)
{
	return InElement != nullptr && InElement->IsIn(&FindInstancingRoot(InOwner));
}

FName Record::Private::GetElementListName(const UObject& InOwner, const UObject* InElement)
{
	return IsElementSubObject(InOwner, InElement) ? InElement->GetFName() : NAME_None;
}

/** FEntityMetaDataSavedComponentHeader::SubObjects, whose keys carry the operations on header entries. */
static const FMapProperty& GetSubObjectsMapProperty()
{
	return *CastFieldChecked<FMapProperty>(FEntityMetaDataSavedComponentHeader::StaticStruct()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(FEntityMetaDataSavedComponentHeader, SubObjects)));
}

static FOverriddenPropertyNodeID GetSubObjectNodeID(const FEntityMetaDataRecordPath& InSubObjectPropertyPath)
{
	return FOverriddenPropertyNodeID::FromMapKey(GetSubObjectsMapProperty().KeyProp, &InSubObjectPropertyPath);
}

/** The node of the header's subobject map in a header's override set; null when it has none. */
static const FOverriddenPropertyNode* FindSubObjectsMapNode(const FOverriddenPropertySet& InOverrides)
{
	return InOverrides.GetRootOverriddenPropertyNode().FindNode(FOverriddenPropertyNodeID(&GetSubObjectsMapProperty()));
}

/** Fills InType's value at InOutDestination (this level's object at InSubObjectPropertyPath) from its archetype InArchetype; see ConvertPayload. */
static void ConvertObjectValues(const UScriptStruct& InType, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const Record::Private::FPayloadArchetype& InArchetype, Record::Private::FConvertContext& InOutContext, void* InOutDestination)
{
	using FPayloadArchetype = Record::Private::FPayloadArchetype;
	const FPayloadArchetype::FParentLevel* ParentLevel = InArchetype.Source.TryGet<FPayloadArchetype::FParentLevel>();
	const FPayloadArchetype::FClassDefaults* ClassDefaults = InArchetype.Source.TryGet<FPayloadArchetype::FClassDefaults>();
	for (TFieldIterator<FProperty> It(&InType); It; ++It)
	{
		const FProperty& Field = **It;
		void* FieldValue = Field.ContainerPtrToValuePtr<void>(InOutDestination);
		const FStructProperty* StructField = CastField<FStructProperty>(&Field);
		// Only a struct field can hold a subobject: no other field's path is built
		const FEntityMetaDataRecordPath ChildPath = StructField != nullptr ? InSubObjectPropertyPath.Join(Field.GetFName()) : FEntityMetaDataRecordPath();
		const FEntityMetaDataSavedComponentSubObjectEntry* Entry = StructField != nullptr ? InOutContext.Header.SubObjects.Find(ChildPath) : nullptr;
		if (Entry != nullptr && StructField->Struct != nullptr && Generated::IsGeneratedStruct(*StructField->Struct))
		{
			// A subobject: from its archetype
			const UClass* Class = InOutContext.Header.FindSubObjectClass(ChildPath);
			if (Class != nullptr)
			{
				ConvertObjectValues(*StructField->Struct, ChildPath, Record::Private::FindPayloadArchetype(InArchetype, ChildPath, *Entry, *Class, InOutContext), InOutContext, FieldValue);
			}
			continue;
		}
		if (InArchetype.Source.IsType<FPayloadArchetype::FNone>())
		{
			// No archetype: the field keeps its struct default
			continue;
		}
		if (ParentLevel != nullptr)
		{
			const FProperty* ParentField = ParentLevel->Type != nullptr ? ParentLevel->Type->FindPropertyByName(Field.GetFName()) : nullptr;
			if (ParentField != nullptr && ParentField->SameType(&Field))
			{
				Field.CopyCompleteValue(FieldValue, ParentField->ContainerPtrToValuePtr<void>(ParentLevel->Value));
			}
			continue;
		}
		if (ClassDefaults == nullptr || ClassDefaults->Object == nullptr)
		{
			continue;
		}
		const UObject& Defaults = *ClassDefaults->Object;
		const FProperty* DefaultsProperty = FindFProperty<FProperty>(Defaults.GetClass(), Field.GetFName());
		if (DefaultsProperty == nullptr)
		{
			continue;
		}
		if (const FArrayProperty* Array = CastField<FArrayProperty>(DefaultsProperty); Array != nullptr && Generated::IsSubObjectArrayField(*Defaults.GetClass(), *Array))
		{
			TArray<FName>& Names = *static_cast<TArray<FName>*>(FieldValue);
			Names.Reset();
			for (const UObject* Element : GetArrayElements(Defaults, *Array))
			{
				Names.Add(GetElementListName(Defaults, Element));
			}
			continue;
		}
		CopyFieldValue(Defaults, *DefaultsProperty, Field, /*bSavedObject*/ false, InOutDestination);
	}
}

/**
 * The defaults levels GetDefaultsLevel made, by class; emptied whenever the generated structs are invalidated, and when the engine prepares
 * to exit (FCoreDelegates::OnPreExit).
 *
 * Each level's payload is a value of a generated struct, which the exit purge (PurgeAllUObjectsOnExit, run from FCoreDelegates::OnExit)
 * frees whatever references it; a payload destroyed after the purge would read its freed struct (FInstancedStruct::Reset). So the levels
 * are freed at OnPreExit, broadcast before OnExit, and the map itself is never destroyed: a level made after OnPreExit is left to the
 * process exit instead of being destroyed after the purge.
 */
static TMap<TObjectKey<UClass>, TUniquePtr<Record::FComponentLevel>>& GetDefaultsLevels()
{
	static TMap<TObjectKey<UClass>, TUniquePtr<Record::FComponentLevel>>& Levels = *new TMap<TObjectKey<UClass>, TUniquePtr<Record::FComponentLevel>>();
	static const FDelegateHandle Handle = Generated::Private::OnGeneratedStructsInvalidated().AddLambda([]()
	{
		Levels.Reset();
	});
	static const FDelegateHandle ExitHandle = FCoreDelegates::OnPreExit.AddLambda([]()
	{
		Levels.Empty();
	});
	return Levels;
}

bool Record::Private::HasValueOperation(const FOverriddenPropertyNode* InNode)
{
	return InNode != nullptr && InNode->GetOperation() != EOverriddenPropertyOperation::None && InNode->GetOperation() != EOverriddenPropertyOperation::SubObjectsShadowing;
}

void Record::Private::SetReplaced(const FOverriddenPropertyNodeID& InID, FOverriddenPropertySet& OutSet, FOverriddenPropertyNode& InOutParent)
{
	FOverriddenPropertyNode& Node = FindOrAddChild(InID, InOutParent, OutSet);
	Node.GetSubPropertyNodes().Reset();
	Node.SetOperation(EOverriddenPropertyOperation::Replace);
}

EOverriddenPropertyOperation Record::Private::GetSubObjectOperation(const FOverriddenPropertySet& InOverrides, const FEntityMetaDataRecordPath& InSubObjectPropertyPath)
{
	const FOverriddenPropertyNode* MapNode = FindSubObjectsMapNode(InOverrides);
	const FOverriddenPropertyNode* Node = MapNode != nullptr ? MapNode->FindNode(GetSubObjectNodeID(InSubObjectPropertyPath)) : nullptr;
	return Node != nullptr ? Node->GetOperation() : EOverriddenPropertyOperation::None;
}

Record::Private::FHeaderOperations::FHeaderOperations(FOverriddenPropertySet& InOutHeaderOverrides)
	: HeaderOverrides(InOutHeaderOverrides)
{
}

void Record::Private::FHeaderOperations::AddSubObject(const FEntityMetaDataRecordPath& InSubObjectPropertyPath)
{
	SetSubObjectOperation(InSubObjectPropertyPath, EOverriddenPropertyOperation::Add);
}

void Record::Private::FHeaderOperations::RemoveSubObject(const FEntityMetaDataRecordPath& InSubObjectPropertyPath)
{
	SetSubObjectOperation(InSubObjectPropertyPath, EOverriddenPropertyOperation::Remove);
}

void Record::Private::FHeaderOperations::ReplaceField(FName InFieldName)
{
	SetReplaced(FOverriddenPropertyNodeID(FEntityMetaDataSavedComponentHeader::StaticStruct()->FindPropertyByName(InFieldName)), HeaderOverrides, HeaderOverrides.GetRootOverriddenPropertyNode());
}

void Record::Private::FHeaderOperations::SetSubObjectOperation(const FEntityMetaDataRecordPath& InSubObjectPropertyPath, EOverriddenPropertyOperation InOperation)
{
	FOverriddenPropertyNode& Root = HeaderOverrides.GetRootOverriddenPropertyNode();
	MarkModified(Root);
	const FOverriddenPropertyNodeID MapID(&GetSubObjectsMapProperty());
	FOverriddenPropertyNode* MapNode = Root.FindNode(MapID);
	if (MapNode == nullptr)
	{
		MapNode = HeaderOverrides.RestoreSubPropertyOperation(EOverriddenPropertyOperation::Modified, Root, MapID);
	}
	if (FOverriddenPropertyNode* Existing = MapNode->FindNode(GetSubObjectNodeID(InSubObjectPropertyPath)))
	{
		Existing->SetOperation(InOperation);
		return;
	}
	HeaderOverrides.RestoreSubPropertyOperation(InOperation, *MapNode, GetSubObjectNodeID(InSubObjectPropertyPath));
}

FString Record::Private::MakeSubObjectNameChainKey(TConstArrayView<FName> InSubObjectNameChain)
{
	TStringBuilder<256> Key;
	for (const FName Name : InSubObjectNameChain)
	{
		Key << TEXT('/');
		Name.AppendString(Key);
	}
	return FString(Key.ToView());
}

FString Record::Private::MakeSubObjectNameChainKey(const FEntityMetaDataSavedComponentSubObjectEntry& InEntry)
{
	// No component in the subobject's outer chain: its name alone
	return InEntry.SubObjectNameChain.IsEmpty() ? MakeSubObjectNameChainKey(MakeArrayView(&InEntry.SubObjectName, 1)) : MakeSubObjectNameChainKey(InEntry.SubObjectNameChain);
}

TMap<FString, FEntityMetaDataRecordPath> Record::Private::IndexBySubObjectNameChainKeys(const FEntityMetaDataComponentHeader& InHeader)
{
	TMap<FString, FEntityMetaDataRecordPath> PropertyPathsBySubObjectNameChainKey;
	TArray<FEntityMetaDataRecordPath> SubObjectPropertyPaths;
	InHeader.SubObjects.GetKeys(SubObjectPropertyPaths);
	// Shorter paths first, paths of equal length in text order, so that the path kept for a subobject several paths name does not depend
	// on the map's order
	Algo::Sort(SubObjectPropertyPaths, &FEntityMetaDataRecordPath::LessByTextLengthThenText);
	for (const FEntityMetaDataRecordPath& Path : SubObjectPropertyPaths)
	{
		PropertyPathsBySubObjectNameChainKey.Add(MakeSubObjectNameChainKey(InHeader.SubObjects[Path]), Path);
	}
	return PropertyPathsBySubObjectNameChainKey;
}

const void* Record::Private::FindValueAtPath(const UScriptStruct& InType, const void* InMemory, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const UScriptStruct*& OutType)
{
	OutType = &InType;
	const void* Value = InMemory;
	for (const FEntityMetaDataRecordPathSegment& Segment : InSubObjectPropertyPath)
	{
		const FStructProperty* Field = CastField<FStructProperty>(Segment.FindFieldIn(*OutType));
		if (Field == nullptr || Field->Struct == nullptr)
		{
			OutType = nullptr;
			return nullptr;
		}
		Value = Field->ContainerPtrToValuePtr<void>(Value);
		OutType = Field->Struct;
	}
	return Value;
}

/**
 * The archetype loading pairs InEntry's subobject (of InClass, its subobject name chain key InSubObjectNameChainKey) with, found from the
 * archetype of its real outer; none when it pairs with nothing (new at its level). See FindPayloadArchetype, cases 1 and 2.
 */
static Record::Private::FPayloadArchetype FindArchetypeUnderRealOuter(const FEntityMetaDataSavedComponentSubObjectEntry& InEntry, const UClass& InClass, const FString& InSubObjectNameChainKey, const Record::Private::FConvertContext& InContext)
{
	using FPayloadArchetype = Record::Private::FPayloadArchetype;
	// The names from the component down to the subobject (an entry with no component in its outer chain: its name alone, as its key)
	const TConstArrayView<FName> NameChain = InEntry.SubObjectNameChain.IsEmpty() ? MakeArrayView(&InEntry.SubObjectName, 1) : MakeArrayView(InEntry.SubObjectNameChain);
	// The nearest outer whose archetype is known: the real outer when it was paired before, else one of its outers, at least the component
	// (the empty key)
	const FPayloadArchetype* OuterArchetype = nullptr;
	int32 NumOuterNames = NameChain.Num() - 1;
	for (; NumOuterNames >= 0; --NumOuterNames)
	{
		OuterArchetype = InContext.ArchetypesBySubObjectNameChainKey.Find(Record::Private::MakeSubObjectNameChainKey(NameChain.Left(NumOuterNames)));
		if (OuterArchetype != nullptr)
		{
			break;
		}
	}
	if (OuterArchetype == nullptr)
	{
		return FPayloadArchetype();
	}
	FPayloadArchetype SubObjectArchetype;
	if (OuterArchetype->Source.IsType<FPayloadArchetype::FParentLevel>())
	{
		// 1. The outer continues a parent level subobject, or is the component: the parent level's subobject of the same subobject name chain
		// key ("/TanWrapper_0/DirtTexture_0")
		const FEntityMetaDataRecordPath* ParentPathOfSameName = InContext.ParentPropertyPathsBySubObjectNameChainKey.Find(InSubObjectNameChainKey);
		const FEntityMetaDataSavedComponentSubObjectEntry* ParentEntryOfSameName = ParentPathOfSameName != nullptr ? InContext.ParentHeader.SubObjects.Find(*ParentPathOfSameName) : nullptr;
		if (ParentEntryOfSameName != nullptr && RecordLoadingRules::PairsWithArchetype(InEntry.SubObjectName, InClass, ParentEntryOfSameName->SubObjectName, InContext.ParentHeader.FindSubObjectClass(*ParentPathOfSameName)))
		{
			FPayloadArchetype::FParentLevel ParentLevel;
			ParentLevel.Path = *ParentPathOfSameName;
			ParentLevel.Value = InContext.ParentType != nullptr ? Record::Private::FindValueAtPath(*InContext.ParentType, InContext.ParentMemory, ParentLevel.Path, ParentLevel.Type) : nullptr;
			SubObjectArchetype.Source.Emplace<FPayloadArchetype::FParentLevel>(ParentLevel);
		}
		return SubObjectArchetype;
	}
	const FPayloadArchetype::FClassDefaults* OuterClassDefaults = OuterArchetype->Source.TryGet<FPayloadArchetype::FClassDefaults>();
	if (OuterClassDefaults != nullptr && OuterClassDefaults->Object != nullptr)
	{
		// 2. The outer starts from a class-defaults object: the default subobject found under it name by name, as loading searches each outer's
		// archetype in turn
		const UObject* DefaultSubObjectOfSameName = OuterClassDefaults->Object;
		for (int32 Index = NumOuterNames; Index < NameChain.Num() && DefaultSubObjectOfSameName != nullptr; ++Index)
		{
			DefaultSubObjectOfSameName = static_cast<const UObject*>(FindObjectWithOuter(DefaultSubObjectOfSameName, nullptr, NameChain[Index]));
		}
		if (DefaultSubObjectOfSameName != nullptr && RecordLoadingRules::PairsWithArchetype(InEntry.SubObjectName, InClass, DefaultSubObjectOfSameName->GetFName(), DefaultSubObjectOfSameName->GetClass()))
		{
			SubObjectArchetype.Source.Emplace<FPayloadArchetype::FClassDefaults>(FPayloadArchetype::FClassDefaults{ DefaultSubObjectOfSameName });
		}
	}
	return SubObjectArchetype;
}

Record::Private::FPayloadArchetype Record::Private::FindPayloadArchetype(const FPayloadArchetype& InOwnerArchetype, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const FEntityMetaDataSavedComponentSubObjectEntry& InEntry, const UClass& InClass, FConvertContext& InOutContext)
{
	// Only called for a subobject: the component itself is the owner of the first subobjects
	if (!ensure(!InSubObjectPropertyPath.IsEmpty()))
	{
		return FPayloadArchetype();
	}
	const FString SubObjectNameChainKey = MakeSubObjectNameChainKey(InEntry);
	// 1. and 2.: the subobject of the same name under the archetype of its real outer, in the parent level or the class defaults
	FPayloadArchetype SubObjectArchetype = FindArchetypeUnderRealOuter(InEntry, InClass, SubObjectNameChainKey, InOutContext);
	if (SubObjectArchetype.Source.IsType<FPayloadArchetype::FNone>())
	{
		// 3. No subobject of that name to continue: new at this level, it starts from its class default object. Listed whatever its owner
		// starts from: under an owner new at this level too (class defaults), it still gets its class default object's subobjects on load, which
		// CheckNewSubObjectDefaults checks at every depth
		if (!InOwnerArchetype.Source.IsType<FPayloadArchetype::FNone>() && InOutContext.OutNewSubObjects != nullptr)
		{
			InOutContext.OutNewSubObjects->Add(InSubObjectPropertyPath);
		}
		SubObjectArchetype.Source.Emplace<FPayloadArchetype::FClassDefaults>(FPayloadArchetype::FClassDefaults{ InClass.GetDefaultObject() });
	}
	// The subobjects whose real outer this subobject is start their search from it
	InOutContext.ArchetypesBySubObjectNameChainKey.Add(SubObjectNameChainKey, SubObjectArchetype);
	return SubObjectArchetype;
}

bool Record::MakeDefaultsLevel(const UClass& InComponentClass, FComponentLevel& OutComponentLevel)
{
	// The class default object of a component class is a component; any other class has no defaults level
	const verse::component* ClassDefaults = Cast<verse::component>(InComponentClass.GetDefaultObject());
	if (ClassDefaults == nullptr || !Private::CaptureComponentLevelImpl(*ClassDefaults, /*Save*/ nullptr, OutComponentLevel))
	{
		return false;
	}
	OutComponentLevel.HeaderOverrides.Reset();
	OutComponentLevel.PayloadOverrides.Reset();
	return true;
}

bool Record::ConvertPayload(const UClass& InComponentClass, const FEntityMetaDataComponentHeader* InParentHeader, const FInstancedStruct& InParentPayload, const FEntityMetaDataComponentHeader* InHeader, FInstancedStruct& OutPayload, TArray<FEntityMetaDataRecordPath>* OutNewSubObjects)
{

	const UScriptStruct* PayloadStruct = InHeader != nullptr ? Generated::GetPayloadStruct(InComponentClass, *InHeader) : nullptr;
	if (PayloadStruct == nullptr)
	{
		return false;
	}
	OutPayload.InitializeAs(PayloadStruct);

	static const FEntityMetaDataComponentHeader EmptyHeader;
	Private::FConvertContext Context
	{
		.ComponentClass = InComponentClass,
		.ParentHeader = InParentHeader != nullptr ? *InParentHeader : EmptyHeader,
		.ParentType = InParentPayload.GetScriptStruct(),
		.ParentMemory = InParentPayload.GetMemory(),
		.Header = *InHeader,
		.OutNewSubObjects = OutNewSubObjects,
	};
	Context.ParentPropertyPathsBySubObjectNameChainKey = Private::IndexBySubObjectNameChainKeys(Context.ParentHeader);

	// The component itself continues the parent level's (paired by the record's component rules); with none, its class defaults
	Private::FPayloadArchetype Root;
	if (Context.ParentType != nullptr)
	{
		Private::FPayloadArchetype::FParentLevel ParentLevel;
		ParentLevel.Type = Context.ParentType;
		ParentLevel.Value = Context.ParentMemory;
		Root.Source.Emplace<Private::FPayloadArchetype::FParentLevel>(ParentLevel);
	}
	else
	{
		Root.Source.Emplace<Private::FPayloadArchetype::FClassDefaults>(Private::FPayloadArchetype::FClassDefaults{ InComponentClass.GetDefaultObject() });
	}
	// The component is the outer the archetype search of its direct subobjects starts from (the empty subobject name chain key)
	Context.ArchetypesBySubObjectNameChainKey.Add(FString(), Root);
	ConvertObjectValues(*PayloadStruct, FEntityMetaDataRecordPath(), Root, Context, OutPayload.GetMutableMemory());
	return true;
}

FOverriddenPropertyNode* Record::CopyOperationTree(const FOverriddenPropertyNode& InFrom, const FOverriddenPropertyNodeID& InToID, FOverriddenPropertySet& OutToSet, FOverriddenPropertyNode& OutToParent)
{
	FOverriddenPropertyNode* To = OutToSet.RestoreSubPropertyOperation(InFrom.GetOperation(), OutToParent, InToID);
	for (const FOverriddenPropertyNode& FromSubNode : InFrom.GetSubPropertyNodes())
	{
		CopyOperationTree(FromSubNode, FromSubNode.GetNodeID(), OutToSet, *To);
	}
	return To;
}

const Record::FComponentLevel* Record::GetDefaultsLevel(const UClass& InComponentClass)
{
	check(IsInGameThread());
	// Freed when the generated structs are dropped; only a use scope defers that while the caller reads the level
	ensureMsgf(Generated::Private::IsMetaDataUseScopeOpen(), TEXT("Record::GetDefaultsLevel called without an FMetaDataUseScope: the level it returns can be freed while it is read"));
	TMap<TObjectKey<UClass>, TUniquePtr<FComponentLevel>>& Levels = GetDefaultsLevels();
	// A level made from types since dropped (the class was reinstanced) is made again
	if (const TUniquePtr<FComponentLevel>* Found = Levels.Find(&InComponentClass); Found != nullptr && (*Found)->Payload.GetScriptStruct() != nullptr && Generated::GetGeneratedStructSourceClass(*(*Found)->Payload.GetScriptStruct()) == &InComponentClass)
	{
		return Found->Get();
	}
	TUniquePtr<FComponentLevel> Level = MakeUnique<FComponentLevel>();
	if (!MakeDefaultsLevel(InComponentClass, *Level))
	{
		return nullptr;
	}
	if (TUniquePtr<FComponentLevel>* Stale = Levels.Find(&InComponentClass); Stale != nullptr && Stale->IsValid() && Generated::IsMetaDataInUse())
	{
		// A level handed out earlier may still be read: freed once the metadata in use is released
		Generated::DeferWhileMetaDataInUse([Retired = TSharedPtr<FComponentLevel>(Stale->Release())]() {});
	}
	return Levels.Add(&InComponentClass, MoveTemp(Level)).Get();
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
