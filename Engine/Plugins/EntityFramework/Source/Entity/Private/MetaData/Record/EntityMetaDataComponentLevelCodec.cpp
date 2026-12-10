// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * One component at one inheritance level, encoded as deltas over its parent level (write) and decoded back as loading reads it (compose).
 */

#include "MetaData/Record/EntityMetaDataComponentLevelCodec.h"

#if WITH_EDITORONLY_DATA

#include "Algo/AnyOf.h"
#include "Assets/AssetTypes.h"
#include "Component.h"
#include "Entity.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsPrivate.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "MetaData/Record/EntityMetaDataComponentLevelPrivate.h"
#include "MetaData/Record/EntityMetaDataComponentLevel.h"
#include "MetaData/Record/EntityMetaDataRecordFormat.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
#include "Algo/Sort.h"

namespace UE::EntityMetaData
{

/**
 * The class loading creates a subobject with: the subobject the level's package saves at InSubObjectNameChain under the component.
 *
 * Results:
 *   - its export's class after the instance-only class redirects (RecordLoadingRules::GetExportClassPathOnLoad);
 *   - unset when the package saves no subobject there;
 *   - a null path when loading drops the subobject (an instance-only redirect removes its class).
 */
static TOptional<FSoftClassPath> FindSubObjectExportClassPathOnLoad(const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, TConstArrayView<FName> InSubObjectNameChain)
{
	const FSoftClassPath* Saved = InExportClasses.FindSubObjectExportClass(InComponentName, InSubObjectNameChain);
	if (Saved == nullptr)
	{
		return TOptional<FSoftClassPath>();
	}
	bool bDropped = false;
	const FTopLevelAssetPath OnLoad = RecordLoadingRules::GetExportClassPathOnLoad(Saved->GetAssetPath(), bDropped);
	return bDropped ? FSoftClassPath() : FSoftClassPath(OnLoad.ToString());
}

/** Removes the node of the subobject's value at InSubObjectPropertyPath from a payload's override set, with everything under it. */
static void RemoveOperationsAt(const UScriptStruct& InPayloadStruct, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, FOverriddenPropertySet& InOutOverrides)
{
	const FEntityMetaDataRecordPath& RecordPath = InSubObjectPropertyPath;
	FOverriddenPropertyNode* Node = &InOutOverrides.GetRootOverriddenPropertyNode();
	const UStruct* Struct = &InPayloadStruct;
	for (int32 Index = 0; Index < RecordPath.Num(); ++Index)
	{
		const FStructProperty* Field = Struct != nullptr ? CastField<FStructProperty>(RecordPath[Index].FindFieldIn(*Struct)) : nullptr;
		if (Field == nullptr)
		{
			return;
		}
		const FOverriddenPropertyNodeID ID(Field);
		if (Index == RecordPath.Num() - 1)
		{
			Node->GetSubPropertyNodes().RemoveAll([&ID](const FOverriddenPropertyNode& SubNode) { return SubNode.GetNodeID() == ID; });
			return;
		}
		Node = Node->FindNode(ID);
		if (Node == nullptr)
		{
			return;
		}
		Struct = Field->Struct;
	}
}

/** The element list of the array field InField of the subobject at InOwner (empty: the component) in a payload; null when the payload has none. */
static const TArray<FName>* FindElementList(const FInstancedStruct& InPayload, const FEntityMetaDataRecordPath& InOwner, FName InField)
{
	const UScriptStruct* OwnerType = nullptr;
	const void* OwnerValue = InPayload.GetScriptStruct() != nullptr ? Record::Private::FindValueAtPath(*InPayload.GetScriptStruct(), InPayload.GetMemory(), InOwner, OwnerType) : nullptr;
	const FArrayProperty* List = OwnerType != nullptr && OwnerValue != nullptr ? CastField<FArrayProperty>(OwnerType->FindPropertyByName(InField)) : nullptr;
	return List != nullptr && CastField<FNameProperty>(List->Inner) != nullptr ? List->ContainerPtrToValuePtr<TArray<FName>>(OwnerValue) : nullptr;
}

/**
 * Removes from InOutComponentLevel's header the inherited element entries whose element this level's array list no longer holds, with everything
 * under them, and converts the payload to the remaining header.
 *
 * Which entries: inherited ones (no level operation in InOwnOperations). Entries the level wrote itself stay: those subobjects were saved
 * with the level, referenced or not, and are templates of their name in the derived levels.
 *
 * Why: loading instances only the elements an array references. A level whose list was saved whole without an element the parent level got
 * since has no subobject of that name for derived levels to pair with (RecordLoadingRules::PairsWithArchetype finds none; they start from
 * the class defaults).
 *
 * @return False when the payload cannot be converted to the remaining header.
 */
static bool RemoveUnlistedElements(const UClass& InComponentClass, const TMap<FEntityMetaDataRecordPath, EOverriddenPropertyOperation>& InOwnOperations, Record::FComponentLevel& InOutComponentLevel)
{
	FEntityMetaDataComponentHeader& Header = InOutComponentLevel.Header.GetValue();
	TArray<FEntityMetaDataRecordPath> Unlisted;
	for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : Header.SubObjects)
	{
		const FEntityMetaDataRecordPath& Path = Pair.Key;
		if (Path.IsEmpty() || !Path.GetLast().IsElement())
		{
			continue;
		}
		const FEntityMetaDataRecordPathSegment& Last = Path.GetLast();
		const TArray<FName>* List = FindElementList(InOutComponentLevel.Payload, Path.GetParent(), Last.Field);
		if (List != nullptr && !RecordLoadingRules::IsElementInstanced(List->Contains(Last.Element), InOwnOperations.Contains(Pair.Key)))
		{
			Unlisted.Add(Pair.Key);
		}
	}
	if (Unlisted.IsEmpty())
	{
		return true;
	}
	const FEntityMetaDataComponentHeader ReadHeader = Header;
	for (auto It = Header.SubObjects.CreateIterator(); It; ++It)
	{
		const FEntityMetaDataRecordPath& Key = It->Key;
		if (Unlisted.ContainsByPredicate([&Key](const FEntityMetaDataRecordPath& Path) { return Key.IsAtOrUnder(Path); }))
		{
			UE_LOGF(LogEntity, Verbose, "Entity metadata: subobject '%ls' is not instanced at this level: its array no longer lists it.", *Key.ToString());
			Header.SubObjectClasses.Remove(It->Key);
			It.RemoveCurrent();
		}
	}
	FInstancedStruct Reduced;
	if (!Record::ConvertPayload(InComponentClass, &ReadHeader, InOutComponentLevel.Payload, &Header, Reduced))
	{
		return false;
	}
	InOutComponentLevel.Payload = MoveTemp(Reduced);
	return true;
}

/**
 * Gives every path of InOutComponentLevel naming the same subobject the value of the path this level holds that subobject at (an own entry, Add
 * first): a subobject has one value whatever references it.
 *
 * Why: loading ends with one object, but the payload holds one value per subobject property path. Two paths naming one object would
 * otherwise read two values: this level's at the path it holds, the parent level's at the other.
 *
 * Which paths name the same subobject: the same subobject name chain key (Record::Private::MakeSubObjectNameChainKey: the subobject's real
 * outer chain under the component, and its name). The names under one outer are unique, so one key is one object.
 *
 * When: two paths (fields or array elements, in any combination) reference subobjects of one key.
 *
 * Example: a prefab P_Truck whose component Body has two material slot fields, Tan and Trim, and Truck_1, an instance of P_Truck.
 *   - In Truck_1, a red material is put on Tan: its wrapper is created under Truck_1's Body, named after the wrapper's class with the first
 *     free index, <class>_0. Truck_1 saves it, with Color = Red.
 *   - In P_Truck, the same red material is later put on Trim: its wrapper gets the same name, <class>_0, the first free one under P_Truck's
 *     Body (a name is unique under one outer only). P_Truck saves it, with Color = Brown.
 *   - What loading Truck_1 does:
 *       - Tan: Truck_1's package saved <class>_0 there, so loading creates it under Truck_1's Body, with Color = Red;
 *       - Trim: Truck_1's package saved nothing there, so loading fills it with Truck_1's own copy of the wrapper P_Truck has in Trim.
 *         That copy is the object under Truck_1's Body named like P_Truck's wrapper, <class>_0, and one already exists: the one in Tan.
 *         Loading takes it instead of creating a second one (RecordLoadingRules::IsOneObjectOnLoad);
 *       - so Truck_1 has one wrapper, referenced by both Tan and Trim, with Color = Red. P_Truck's brown wrapper is only its archetype.
 *   - What the record holds before this function: Tan.Color = Red (Truck_1's own entry) and Trim.Color = Brown (inherited from P_Truck's
 *     level, since Truck_1 saved nothing at Trim).
 *   - What this function does: gives Trim the value of Tan, so both read Color = Red, as the loaded Truck_1 shows.
 *   Measured against loading, for two single fields of one class, by the parity test Parity.NestedSubObjectsTwoFields.
 *
 * @return False, with the two paths in OutError, when two such subobjects are not one once loaded, which the record does not represent: the
 *   component is left unresolved.
 */
static bool ShareValuesOfOneObject(const TMap<FEntityMetaDataRecordPath, EOverriddenPropertyOperation>& InOwnOperations, Record::FComponentLevel& InOutComponentLevel, FString& OutError)
{
	const FEntityMetaDataComponentHeader& Header = InOutComponentLevel.Header.GetValue();
	TArray<FEntityMetaDataRecordPath> SubObjectPropertyPaths;
	Header.SubObjects.GetKeys(SubObjectPropertyPaths);
	// Shorter paths first, paths of equal length in text order, so that the order of a group's paths does not depend on the map's order
	Algo::Sort(SubObjectPropertyPaths, &FEntityMetaDataRecordPath::LessByTextLengthThenText);
	TMap<FString, TArray<FEntityMetaDataRecordPath>> PropertyPathsBySubObjectNameChainKey;
	for (const FEntityMetaDataRecordPath& Path : SubObjectPropertyPaths)
	{
		PropertyPathsBySubObjectNameChainKey.FindOrAdd(Record::Private::MakeSubObjectNameChainKey(Header.SubObjects[Path])).Add(Path);
	}
	const UScriptStruct* PayloadStruct = InOutComponentLevel.Payload.GetScriptStruct();
	for (const TPair<FString, TArray<FEntityMetaDataRecordPath>>& Group : PropertyPathsBySubObjectNameChainKey)
	{
		if (Group.Value.Num() < 2 || PayloadStruct == nullptr)
		{
			continue;
		}
		const FEntityMetaDataRecordPath* Held = RecordLoadingRules::ChooseObjectValuePath(Group.Value, InOwnOperations);
		const UScriptStruct* HeldType = nullptr;
		const void* HeldValue = Held != nullptr ? Record::Private::FindValueAtPath(*PayloadStruct, InOutComponentLevel.Payload.GetMemory(), *Held, HeldType) : nullptr;
		if (HeldValue == nullptr)
		{
			continue;
		}
		const FEntityMetaDataSavedComponentSubObjectEntry& HeldEntry = Header.SubObjects[*Held];
		const UClass* HeldClass = Header.FindSubObjectClass(*Held);
		for (const FEntityMetaDataRecordPath& Path : Group.Value)
		{
			if (Path == *Held || InOwnOperations.Contains(Path))
			{
				continue;
			}
			const FEntityMetaDataSavedComponentSubObjectEntry& OtherEntry = Header.SubObjects[Path];
			if (HeldClass == nullptr || !RecordLoadingRules::IsOneObjectOnLoad(HeldEntry.SubObjectName, *HeldClass, OtherEntry.SubObjectName, Header.FindSubObjectClass(Path)))
			{
				OutError = FString::Printf(TEXT("subobjects '%s' and '%s' have one name but are not one object once loaded"), *Held->ToString(), *Path.ToString());
				return false;
			}
			const UScriptStruct* Type = nullptr;
			void* Value = const_cast<void*>(Record::Private::FindValueAtPath(*PayloadStruct, InOutComponentLevel.Payload.GetMemory(), Path, Type));
			// A path whose value has another generated struct (the other entry of a subclass, or other entries under it) keeps its own value,
			// which loading does not give: the one object holds the held path's values
			// @todo_sg_metadata return false here (component unresolved) or copy the shared fields, and keep the path the parent level holds
			// the object at in IndexBySubObjectNameChainKeys (add only if absent), with a subclass variant of Parity.NestedSubObjects. Not
			// reachable today by any known editor action: it needs one name at two paths (a level and its parent level each putting an object
			// of one name in a different field, as above) plus either a subclass object named like its base class's objects (the editor names
			// an object after its own class, <class>_0) or other entries under the two paths.
			if (Value != nullptr && Type == HeldType)
			{
				Type->CopyScriptStruct(Value, HeldValue);
			}
		}
	}
	return true;
}

/**
 * Gives InOutComponentLevel's header entries the operations of its delta over the parent level.
 *
 * Results:
 *   - an entry the capture marked keeps its operation (Add);
 *   - a values-only entry (bValuesOnly) whose path the parent level lacks holds that subobject itself: its flag is cleared;
 *   - an unmarked entry is not written;
 *   - a parent level path this level lacks is Remove.
 */
static void SetHeaderEntryOperations(const FEntityMetaDataComponentHeader& InParentHeader, Record::FComponentLevel& InOutComponentLevel)
{
	FEntityMetaDataComponentHeader& Header = InOutComponentLevel.Header.GetValue();
	if (InOutComponentLevel.HeaderOverrides.GetRootOverriddenPropertyNode().GetOperation() == EOverriddenPropertyOperation::Replace)
	{
		return;
	}
	for (TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : Header.SubObjects)
	{
		// An unmarked entry is not written, even where the live subobject differs from the parent level's (a subobject created in the
		// session starts from its class defaults while its archetype is a template's): the save does not write that reference, so
		// loading instances the field from the archetype again
		const FEntityMetaDataSavedComponentSubObjectEntry* Inherited = InParentHeader.SubObjects.Find(Pair.Key);
		const EOverriddenPropertyOperation Operation = Record::Private::GetSubObjectOperation(InOutComponentLevel.HeaderOverrides, Pair.Key);
		if (Operation != EOverriddenPropertyOperation::None && Inherited == nullptr)
		{
			// Values only for a subobject the parent level lacks at that path: the level holds that subobject itself
			Pair.Value.bValuesOnly = false;
		}
	}
	// A parent level path this level lacks gets its Remove here: it is not automatic.
	// Why:
	//   - the override system marks what this level set, never what it lacks next to its parent level;
	//   - the map delta writes only the entries that have an operation;
	//   - a parent level path this level lacks (the object holding it replaced by one without that subobject, or the field emptied) has no
	//     operation on any live object, so without a Remove here the map merge would keep the parent level's entry on load;
	//   - only the encode knows the parent level, so the Remove is added here, not at capture.
	Record::Private::FHeaderOperations HeaderOperations(InOutComponentLevel.HeaderOverrides);
	for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : InParentHeader.SubObjects)
	{
		if (!Header.SubObjects.Contains(Pair.Key))
		{
			HeaderOperations.RemoveSubObject(Pair.Key);
		}
	}
}

/**
 * The archetype the subobject at InSubObjectPropertyPath of InOutContext.Header starts from on load: in the parent level or the class
 * defaults.
 *
 * How: FindPayloadArchetype from the component down, the component continuing the parent level's.
 *
 * Edge case: FNone when a subobject on the way has no entry or no class in memory.
 */
static Record::Private::FPayloadArchetype FindPathArchetype(const FEntityMetaDataRecordPath& InSubObjectPropertyPath, Record::Private::FConvertContext& InOutContext)
{
	using FPayloadArchetype = Record::Private::FPayloadArchetype;
	if (InSubObjectPropertyPath.IsEmpty())
	{
		FPayloadArchetype Root;
		Root.Source.Emplace<FPayloadArchetype::FParentLevel>();
		return Root;
	}
	const FPayloadArchetype OwnerArchetype = FindPathArchetype(InSubObjectPropertyPath.GetParent(), InOutContext);
	const FEntityMetaDataSavedComponentSubObjectEntry* Entry = InOutContext.Header.SubObjects.Find(InSubObjectPropertyPath);
	const UClass* Class = InOutContext.Header.FindSubObjectClass(InSubObjectPropertyPath);
	const FPayloadArchetype::FClassDefaults* OwnerClassDefaults = OwnerArchetype.Source.TryGet<FPayloadArchetype::FClassDefaults>();
	const bool bOwnerHasArchetype = OwnerArchetype.Source.IsType<FPayloadArchetype::FParentLevel>() || (OwnerClassDefaults != nullptr && OwnerClassDefaults->Object != nullptr);
	if (!bOwnerHasArchetype || Class == nullptr)
	{
		return FPayloadArchetype();
	}
	return Record::Private::FindPayloadArchetype(OwnerArchetype, InSubObjectPropertyPath, *Entry, *Class, InOutContext);
}

/**
 * The subobject name chain of the copy loading makes of InArchetype, the class-defaults object the owner's archetype InOwnerClassDefaults
 * holds in a field, for the owner at InOwnerEntry.
 *
 * Why: instancing puts the copy under the copy of InArchetype's outer (FObjectInstancingGraph), which is not always the owner: a Verse class
 * default that nests one object initializer inside another gives the inner object the class default object as outer.
 *
 * Steps: walk InArchetype's outers up to the first that is the archetype of the owner, or of one of the owner's outers
 * (InContext.ArchetypesBySubObjectNameChainKey); the chain is that object's chain, then the names walked, then InArchetype's name.
 *
 * Example: Truck_1 put a new wrapper RedWrapper_0 (class material_red) in Body's field Tan; material_red's class default nests
 * Dirt := texture_dirt{ Grain := grain_fine{} }, so its GrainFine_0 has the class default object as outer, not DirtTexture_0. For the field
 * Tan.Dirt.Grain (owner DirtTexture_0, chain [RedWrapper_0, DirtTexture_0]), the copy of GrainFine_0 goes under RedWrapper_0, the copy of
 * the class default object: [RedWrapper_0, GrainFine_0].
 *
 * Edge case: no such outer (InArchetype outside the class defaults the owner's chain started from): the chain under the owner.
 */
static TArray<FName> GetInstancedCopyNameChain(const UObject& InArchetype, const UObject& InOwnerClassDefaults, const FEntityMetaDataSavedComponentSubObjectEntry& InOwnerEntry, const Record::Private::FConvertContext& InContext)
{
	const TConstArrayView<FName> OwnerNameChain = InOwnerEntry.SubObjectNameChain;
	TArray<FName> NamesBelowOuter = { InArchetype.GetFName() };
	for (const UObject* Outer = InArchetype.GetOuter(); Outer != nullptr && !Outer->IsA<UPackage>(); Outer = Outer->GetOuter())
	{
		// The owner first, then its outers, nearest first
		for (int32 NumNames = OwnerNameChain.Num(); NumNames >= 0; --NumNames)
		{
			const UObject* ArchetypeOfOuter = nullptr;
			if (NumNames == OwnerNameChain.Num())
			{
				ArchetypeOfOuter = &InOwnerClassDefaults;
			}
			else if (const Record::Private::FPayloadArchetype* Found = InContext.ArchetypesBySubObjectNameChainKey.Find(Record::Private::MakeSubObjectNameChainKey(OwnerNameChain.Left(NumNames))))
			{
				const Record::Private::FPayloadArchetype::FClassDefaults* FoundClassDefaults = Found->Source.TryGet<Record::Private::FPayloadArchetype::FClassDefaults>();
				ArchetypeOfOuter = FoundClassDefaults != nullptr ? FoundClassDefaults->Object : nullptr;
			}
			if (ArchetypeOfOuter == Outer)
			{
				TArray<FName> NameChain(OwnerNameChain.Left(NumNames));
				NameChain.Append(NamesBelowOuter);
				return NameChain;
			}
		}
		NamesBelowOuter.Insert(Outer->GetFName(), 0);
	}
	TArray<FName> NameChain(OwnerNameChain);
	NameChain.Add(InArchetype.GetFName());
	return NameChain;
}

/** What FindSubObjectInstancedFromArchetype finds in the archetype's field. */
enum class EArchetypeFieldSubObject : uint8
{
	/** The archetype holds a subobject there: loading puts a copy of it in the field. */
	Found,
	/** The archetype's field holds no subobject: loading leaves the field empty. */
	Empty,
	/** The owner's archetype, or the field on it, is not known to the record: nothing can be said. */
	Unknown,
};

/**
 * The subobject loading puts in the field: a copy, made by loading, of the subobject the owner's archetype holds in that field.
 *
 * When: the level does not save its own subobject in the single field at InSubObjectPropertyPath. The copy has the name of the archetype's
 * subobject.
 *
 * Where the owner's archetype comes from (FindPathArchetype): its loading pair in the parent level, or its class defaults when it has none
 * (a subobject the level put there itself).
 *
 * Results:
 *   - Out: the subobject's name and subobject name chain under the component: where loading puts the copy, under the copy of the archetype
 *     subobject's outer (the parent level entry's chain, or GetInstancedCopyNameChain for a class-defaults object);
 *   - OutClass: its class;
 *   - returns Found when the archetype holds a subobject there (Out and OutClass are set);
 *   - returns Empty when the archetype's field holds none: the parent level has no entry at the path (its header lists every subobject),
 *     or the class default's field is null. Loading has nothing to instance, and the field stays empty;
 *   - returns Unknown when the owner's archetype is not known (no owner entry, no pair in the parent level nor in the class defaults), or
 *     the class default has no such field.
 *
 * Example: P_Truck's Body holds TanWrapper_0 in Tan, whose field Dirt holds DirtTexture_0, created inside TanWrapper_0. For Truck_1's
 * "Tan.Dirt": [TanWrapper_0, DirtTexture_0]. Had Body's class default nested Dirt in Tan's initializer, DirtTexture_0's outer would be Body
 * and the chain [DirtTexture_0].
 *
 * Edge case: an element of a subobject array, and a field of the component itself, take the parent level's subobject at the same path.
 */
static EArchetypeFieldSubObject FindSubObjectInstancedFromArchetype(const FEntityMetaDataRecordPath& InSubObjectPropertyPath, Record::Private::FConvertContext& InOutContext, FEntityMetaDataSavedComponentSubObjectEntry& Out, FSoftClassPath& OutClass)
{
	auto ParentClassAt = [&InOutContext](const FEntityMetaDataRecordPath& ParentPath)
	{
		const FSoftClassPath* ParentClass = InOutContext.ParentHeader.FindSubObjectClassPath(ParentPath);
		return ParentClass != nullptr ? *ParentClass : FSoftClassPath();
	};
	const FEntityMetaDataRecordPath& Path = InSubObjectPropertyPath;
	const FEntityMetaDataRecordPath Owner = Path.GetParent();
	// The empty path has no last segment: it reads as a field of the component itself
	const FEntityMetaDataRecordPathSegment Segment = Path.IsEmpty() ? FEntityMetaDataRecordPathSegment() : Path.GetLast();
	const FEntityMetaDataSavedComponentSubObjectEntry* OwnerEntry = Owner.IsEmpty() ? nullptr : InOutContext.Header.SubObjects.Find(Owner);
	bool bAtSamePath = Owner.IsEmpty() || Segment.IsElement();
	if (bAtSamePath)
	{
		const FEntityMetaDataSavedComponentSubObjectEntry* ParentEntry = InOutContext.ParentHeader.SubObjects.Find(InSubObjectPropertyPath);
		if (ParentEntry == nullptr)
		{
			return EArchetypeFieldSubObject::Empty;
		}
		OutClass = ParentClassAt(InSubObjectPropertyPath);
		Out.SubObjectName = ParentEntry->SubObjectName;
		Out.SubObjectNameChain = ParentEntry->SubObjectNameChain;
		return EArchetypeFieldSubObject::Found;
	}
	if (OwnerEntry == nullptr)
	{
		return EArchetypeFieldSubObject::Unknown;
	}
	const Record::Private::FPayloadArchetype OwnerArchetype = FindPathArchetype(Owner, InOutContext);
	const Record::Private::FPayloadArchetype::FClassDefaults* OwnerClassDefaults = OwnerArchetype.Source.TryGet<Record::Private::FPayloadArchetype::FClassDefaults>();
	if (const Record::Private::FPayloadArchetype::FParentLevel* OwnerParentLevel = OwnerArchetype.Source.TryGet<Record::Private::FPayloadArchetype::FParentLevel>())
	{
		const FEntityMetaDataRecordPath ParentPath = OwnerParentLevel->Path.Join(Segment);
		const FEntityMetaDataSavedComponentSubObjectEntry* ParentEntry = InOutContext.ParentHeader.SubObjects.Find(ParentPath);
		if (ParentEntry == nullptr)
		{
			return EArchetypeFieldSubObject::Empty;
		}
		OutClass = ParentClassAt(ParentPath);
		Out.SubObjectName = ParentEntry->SubObjectName;
		// The copy goes under the copy of the parent subobject's outer, which has the same name at this level: the parent entry's chain
		Out.SubObjectNameChain = ParentEntry->SubObjectNameChain;
		return EArchetypeFieldSubObject::Found;
	}
	if (OwnerClassDefaults != nullptr && OwnerClassDefaults->Object != nullptr)
	{
		const FObjectProperty* Property = FindFProperty<FObjectProperty>(OwnerClassDefaults->Object->GetClass(), Segment.Field);
		if (Property == nullptr)
		{
			return EArchetypeFieldSubObject::Unknown;
		}
		const UObject* Archetype = Property->GetObjectPropertyValue_InContainer(OwnerClassDefaults->Object);
		if (Archetype == nullptr)
		{
			return EArchetypeFieldSubObject::Empty;
		}
		OutClass = FSoftClassPath(Archetype->GetClass());
		Out.SubObjectName = Archetype->GetFName();
		Out.SubObjectNameChain = GetInstancedCopyNameChain(*Archetype, *OwnerClassDefaults->Object, *OwnerEntry, InOutContext);
		return EArchetypeFieldSubObject::Found;
	}
	return EArchetypeFieldSubObject::Unknown;
}

/**
 * Gives the entries the level's delta wrote (all of them for a header saved whole) the class and name of their subobject
 * (InOutHeader.SubObjectClasses, FEntityMetaDataSavedComponentSubObjectEntry::SubObjectName).
 *
 * Why: the bytes never hold a class; it comes from the subobjects loading would give.
 *
 * Steps, per own entry:
 *   1. Its export at the entry's subobject name chain under the component, of the class the export table names (InExportClasses).
 *   2. The class after the instance-only class redirects (FindSubObjectExportClassPathOnLoad).
 *   3. The name: the last name of the chain.
 *
 * Edge cases:
 *   - the capture writes no entry for a subobject the package does not save (a level where one would be needed is not representable);
 *   - inherited entries stay the parent level's, as the map merge kept them.
 *
 * @return False, with the reason in OutError, when an own entry's subobject has no export, or an instance-only redirect removes its class:
 *   the record says nothing of its class, and its component is left unresolved.
 */
static bool ResolveOwnEntrySubObjects(const FOverriddenPropertySet& InHeaderOverrides, const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, FEntityMetaDataComponentHeader& InOutHeader, FString& OutError)
{
	const bool bWholeHeader = InHeaderOverrides.GetRootOverriddenPropertyNode().GetOperation() == EOverriddenPropertyOperation::Replace;
	for (TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : InOutHeader.SubObjects)
	{
		const EOverriddenPropertyOperation Operation = Record::Private::GetSubObjectOperation(InHeaderOverrides, Pair.Key);
		if (!bWholeHeader && (Operation == EOverriddenPropertyOperation::None || Operation == EOverriddenPropertyOperation::Remove))
		{
			continue;
		}
		FEntityMetaDataSavedComponentSubObjectEntry& Entry = Pair.Value;
		const TOptional<FSoftClassPath> Class = FindSubObjectExportClassPathOnLoad(InExportClasses, InComponentName, Entry.SubObjectNameChain);
		if (!Class.IsSet())
		{
			OutError = FString::Printf(TEXT("subobject '%s' of '%s' names an object its package does not save ('%s'): its class is unknown"), *Pair.Key.ToString(), *InComponentName.ToString(), *FString::JoinBy(Entry.SubObjectNameChain, TEXT("."), [](FName Name) { return Name.ToString(); }));
			return false;
		}
		if (Class->IsNull())
		{
			// An instance-only class redirect removes the subobject's class: loading never creates it, and what the field then holds is not modeled
			OutError = FString::Printf(TEXT("subobject '%s' of '%s' is of a class an instance-only redirect removes ('%s'): loading does not create it"), *Pair.Key.ToString(), *InComponentName.ToString(), *FString::JoinBy(Entry.SubObjectNameChain, TEXT("."), [](FName Name) { return Name.ToString(); }));
			return false;
		}
		// Fill in the class and name, which the bytes do not hold (both transient): the class of the export loading creates, and the last name
		// of the chain. Add replaces what a path inherited from the parent level carried (the parent level's subobject there): this level's own
		// subobject is the one loading creates at the path
		InOutHeader.SubObjectClasses.Add(Pair.Key, *Class);
		Entry.SubObjectName = Entry.SubObjectNameChain.Last();
	}
	return true;
}

/**
 * The parent level's header as the parent of a level's header delta: the same header with an empty UnrecordedSavedValues list. Used by
 * both Record::EncodeComponentLevel and Record::DecodeComponentLevel.
 *
 * Results:
 *   - InParentHeader itself when its list is already empty (almost every level: no copy);
 *   - else a copy of it in OutStorage, with the list emptied.
 *
 * Why: the list is each level's own, never inherited. The bytes write it whole (a Replace) or not at all, so a level that wrote nothing on
 * it reads back an empty list.
 *
 * Why not the parent level's list: the writer's parent level is a capture of the prefab counterpart under today's record rules, the
 * reader's is the parent level as its package saved it. Their lists differ when the rules changed since the parent level was saved.
 *
 * Example: P_Truck saved Body's CastShadow while the rules did not record it: P_Truck's list is [CastShadow]. The rules then record
 * CastShadow, and Truck_1, an instance of P_Truck, sets it and is saved: Truck_1's list is empty, and so is the list it is written over
 * (today's capture of P_Truck). Truck_1 is read over P_Truck as saved: decoded over [CastShadow], Truck_1 would get P_Truck's list, and
 * read stale for a value it saved itself.
 */
static const FEntityMetaDataSavedComponentHeader& GetHeaderDeltaParent(const FEntityMetaDataSavedComponentHeader& InParentHeader, TOptional<FEntityMetaDataSavedComponentHeader>& OutStorage)
{
	if (InParentHeader.UnrecordedSavedValues.IsEmpty())
	{
		return InParentHeader;
	}
	FEntityMetaDataSavedComponentHeader& Copy = OutStorage.Emplace(InParentHeader);
	Copy.UnrecordedSavedValues.Reset();
	return Copy;
}

namespace
{

/**
 * Decodes one component level saved by Record::EncodeComponentLevel (Record::DecodeComponentLevel), one pass per method; holds what the
 * passes share.
 *
 * Passes, in the order DecodeComponentLevel calls them, each once:
 *   1. DecodeHeader: which subobject, of which class, is at each subobject property path.
 *   2. DecodePayload: the values: the parent level's values with this level's delta applied.
 *   3. ApplyLoadingFixes: what loading does beyond reading the saved values.
 *
 * Why three passes: the payload's struct depends on the header (the class of each subobject), so the header is read first.
 *
 * Example used in the comments of the passes: a prefab P_Truck whose mesh component Body has a material slot field Tan holding a material
 * wrapper TanWrapper_0 (class material_tan, Color = Brown), and Truck_1, an instance of P_Truck. Decoding Truck_1's Body over P_Truck's Body:
 *   - DecodeHeader: "Tan" -> [TanWrapper_0], of class material_tan;
 *   - DecodePayload: Tan.Color = Brown from P_Truck, then Truck_1's delta (Color = Red, if Truck_1 set it);
 *   - ApplyLoadingFixes: nothing to fix in this simple case.
 */
class FComponentLevelDecoder
{
public:
	UE_NONCOPYABLE(FComponentLevelDecoder);

	FComponentLevelDecoder(const UClass& InComponentClass, TConstArrayView<uint8> InHeaderBytes, TConstArrayView<uint8> InPayloadBytes, const FEntityMetaDataComponentHeader& InParentHeader, const FInstancedStruct& InParentPayload, const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, Record::EInheritedSubObjectClasses InInheritedClasses, const Record::FRecordTables& InTables, Record::FComponentLevel& OutDecodedComponentLevel);

	bool DecodeHeader();
	bool DecodePayload();
	bool ApplyLoadingFixes();

	/** Why a pass returned false; empty while every pass succeeds. */
	const FString& GetErrorText() const
	{
		return ErrorText;
	}

private:
	/** What the header pass (DecodeHeader) learns about the level's own header entries, for the passes after it. */
	struct FOwnHeaderEntries
	{
		/**
		 * What this level wrote at each subobject property path, under the path's current name (after property redirects).
		 *
		 * Results:
		 *   - Add: the level's own subobject;
		 *   - Modified: values only, for the subobject the level inherits there (FEntityMetaDataSavedComponentSubObjectEntry::bValuesOnly).
		 *
		 * Example: Truck_1 changed Color on the TanWrapper_0 it inherits from P_Truck: "Tan" -> Modified. Truck_1 put its own RedWrapper_0 in Tan
		 * instead: "Tan" -> Add.
		 */
		TMap<FEntityMetaDataRecordPath, EOverriddenPropertyOperation> OperationsByPath;

		/**
		 * By subobject property path, the name of the subobject this level saved values for, where loading drops those values: the field now
		 * holds another subobject (ResolveValuesOnlyEntries). What is dropped is the level's saved values; the field keeps a subobject.
		 *
		 * Example: Truck_1 saved Color = Red for TanWrapper_0 at "Tan", and P_Truck has since replaced it by GoldWrapper_0: "Tan" -> TanWrapper_0.
		 * The field holds GoldWrapper_0, with P_Truck's values.
		 */
		TMap<FEntityMetaDataRecordPath, FName> SubObjectValuesDroppedOnLoad;
	};

	bool DecodeHeaderDelta();
	void ReadOwnOperations();
	void ResolveValuesOnlyEntries();
	void CheckNewSubObjectDefaults();
	void RestoreParentValues();

	/** The class of the component the level belongs to. */
	const UClass& ComponentClass;

	/** The level's saved bytes: the header delta and the payload delta (FEntityMetaDataSavedComponentLevel). */
	const TConstArrayView<uint8> HeaderBytes;
	const TConstArrayView<uint8> PayloadBytes;

	/** The parent level the bytes are a delta over: its header and payload. */
	const FEntityMetaDataComponentHeader& ParentHeader;
	const FInstancedStruct& ParentPayload;

	/** The classes of the objects the level's package saves (FEntityMetaDataRecordDecoded::ExportClasses). */
	const FEntityMetaDataExportClasses& ExportClasses;

	/** The name the level's package saved the component under: where its subobjects' exports are looked up. */
	const FName ComponentName;

	/** Whether the inherited subobjects keep the classes the level's package saved them with (Record::EInheritedSubObjectClasses). */
	const Record::EInheritedSubObjectClasses InheritedClasses;

	/** The record's name and asset path tables, which the bytes index. */
	const Record::FRecordTables& Tables;

	/** The result: the decoded level, filled pass by pass. */
	Record::FComponentLevel& DecodedLevel;

	/** What the header pass learns about the level's own entries (DecodeHeader), for the passes after it. */
	FOwnHeaderEntries OwnEntries;

	/** The parent level's payload converted to this level's struct (DecodePayload), kept for RestoreParentValues. */
	FInstancedStruct PayloadParent;

	/** Why a pass returned false (GetErrorText). */
	FString ErrorText;
};

FComponentLevelDecoder::FComponentLevelDecoder(const UClass& InComponentClass, TConstArrayView<uint8> InHeaderBytes, TConstArrayView<uint8> InPayloadBytes, const FEntityMetaDataComponentHeader& InParentHeader, const FInstancedStruct& InParentPayload, const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, Record::EInheritedSubObjectClasses InInheritedClasses, const Record::FRecordTables& InTables, Record::FComponentLevel& OutDecodedComponentLevel)
	: ComponentClass(InComponentClass)
	, HeaderBytes(InHeaderBytes)
	, PayloadBytes(InPayloadBytes)
	, ParentHeader(InParentHeader)
	, ParentPayload(InParentPayload)
	, ExportClasses(InExportClasses)
	, ComponentName(InComponentName)
	, InheritedClasses(InInheritedClasses)
	, Tables(InTables)
	, DecodedLevel(OutDecodedComponentLevel)
{
}

/**
 * Pass 1: the level's header (DecodedLevel.Header, DecodedLevel.HeaderOverrides), with a class for every entry, and what the level wrote
 * itself (OwnEntries).
 *
 * Steps:
 *   1. DecodeHeaderDelta: the parent level's entries with this level's delta applied, each with its class.
 *   2. ReadOwnOperations: what this level wrote at each path (its own subobject, or values only), under the paths' current names.
 *   3. ResolveValuesOnlyEntries: each values-only entry names the subobject loading now puts in its field.
 *   4. On an instance level, its subobjects keep the class its package saved them with (KEB_InstanceSubObjectKeepsSavedClass); a saved class
 *      not in memory whose package is on disk makes the level not represented (DecodedLevel.bNotRepresentable).
 *
 * @return False when the header bytes are unreadable, or an own entry's subobject has no export (ResolveOwnEntrySubObjects).
 */
bool FComponentLevelDecoder::DecodeHeader()
{
	if (!DecodeHeaderDelta())
	{
		return false;
	}
	ReadOwnOperations();
	ResolveValuesOnlyEntries();
	// An instance level's subobjects keep the classes its package saved them with (RecordLoadingRules::KeepsExportSubObjectClass); the level's
	// values are read into those subobjects
	if (InheritedClasses == Record::EInheritedSubObjectClasses::KeepExportClass)
	{
		// A saved class loading would load but that is not in memory makes the level not represented (ApplyExportSubObjectClasses)
		bool bNotRepresentable = false;
		Record::ApplyExportSubObjectClasses(ExportClasses, ComponentName, *DecodedLevel.Header, bNotRepresentable);
		DecodedLevel.bNotRepresentable = DecodedLevel.bNotRepresentable || bNotRepresentable;
	}
	return true;
}

/**
 * Pass 1, step 1: the parent level's header with this level's delta applied (DecodedLevel.Header, DecodedLevel.HeaderOverrides), each entry
 * with its class.
 *
 * Why: the bytes are a delta of the saved part of the headers, which holds no class (FEntityMetaDataComponentHeader::SubObjectClasses).
 *
 * Where each entry's class comes from:
 *   - an entry the map merge kept from the parent level: the parent level's class at that path;
 *   - an entry this level's delta wrote: the class of its subobject's export (ResolveOwnEntrySubObjects).
 *
 * Example: Truck_1 put a new wrapper RedWrapper_0 (class material_red) in Tan. The merge gives "Tan" -> [RedWrapper_0], first with P_Truck's
 * class at "Tan" (material_tan), then with RedWrapper_0's export class (material_red).
 */
bool FComponentLevelDecoder::DecodeHeaderDelta()
{
	FEntityMetaDataComponentHeader& DecodedHeader = DecodedLevel.Header.Emplace();
	// Decoded over a parent level without unrecorded saved values (GetHeaderDeltaParent): bytes without an operation on the list read an
	// empty list, never the parent level's
	TOptional<FEntityMetaDataSavedComponentHeader> DeltaParentStorage;
	const FEntityMetaDataSavedComponentHeader& DeltaParent = GetHeaderDeltaParent(ParentHeader, DeltaParentStorage);
	if (!Record::DecodeStructDelta(*Generated::GetHeaderStruct(), &DeltaParent, HeaderBytes, Tables, static_cast<FEntityMetaDataSavedComponentHeader*>(&DecodedHeader), DecodedLevel.HeaderOverrides, &ErrorText))
	{
		return false;
	}
	// The bytes hold no class. Every entry first takes the parent level's class at its path, which is right for the entries the map merge
	// kept from the parent level; ResolveOwnEntrySubObjects then gives the level's own entries (those its delta wrote) the class of their
	// subobject
	for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : DecodedHeader.SubObjects)
	{
		if (const FSoftClassPath* ParentClass = ParentHeader.FindSubObjectClassPath(Pair.Key))
		{
			DecodedHeader.SubObjectClasses.Add(Pair.Key, *ParentClass);
		}
	}
	// The classes of the level's own subobjects come from its package's exports, never from its bytes
	return ResolveOwnEntrySubObjects(DecodedLevel.HeaderOverrides, ExportClasses, ComponentName, DecodedHeader, ErrorText);
}

/**
 * Pass 1, step 2: what this level wrote at each subobject property path (OwnEntries.OperationsByPath), under the path's current name; also
 * moves the header's entries to their current names (property redirects, Generated::RedirectSubObjectPropertyPaths).
 *
 * Which entries are the level's own: those its delta wrote, or all of them for a header saved whole.
 *
 * Results:
 *   - Add: the level holds its own subobject there;
 *   - Modified: the level saved only values for the subobject it inherits there (FEntityMetaDataSavedComponentSubObjectEntry::bValuesOnly).
 *
 * Edge case: an entry kept from the parent level carries the parent level's bValuesOnly flag, which says the parent level saved values only,
 * not this level: the flag is cleared on every entry that is not the level's own.
 *
 * Example: Truck_1 changed Color on its TanWrapper_0: "Tan" is read as Modified. Truck_1 put RedWrapper_0 in Tan instead: "Tan" is Add.
 */
void FComponentLevelDecoder::ReadOwnOperations()
{
	FEntityMetaDataComponentHeader& DecodedHeader = *DecodedLevel.Header;
	// The operations by path as read, before the property redirects (the overrides are keyed by the saved paths)
	const bool bWholeHeader = DecodedLevel.HeaderOverrides.GetRootOverriddenPropertyNode().GetOperation() == EOverriddenPropertyOperation::Replace;
	TArray<TPair<FEntityMetaDataRecordPath, EOverriddenPropertyOperation>> ReadOperations;
	for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : DecodedHeader.SubObjects)
	{
		EOverriddenPropertyOperation Operation = Record::Private::GetSubObjectOperation(DecodedLevel.HeaderOverrides, Pair.Key);
		if (bWholeHeader || (Operation != EOverriddenPropertyOperation::None && Operation != EOverriddenPropertyOperation::Remove))
		{
			// The saved header holds Add only (see FEntityMetaDataSavedComponentSubObjectEntry::bValuesOnly): an Add flagged bValuesOnly means
			// the level saved only values for the inherited subobject, read back as Modified; any other own entry is the level's own subobject,
			// Add. bValuesOnly is only set on a single field's entry, never an array element's
			const bool bElement = !Pair.Key.IsEmpty() && Pair.Key.GetLast().IsElement();
			Operation = Pair.Value.bValuesOnly && !bElement ? EOverriddenPropertyOperation::Modified : EOverriddenPropertyOperation::Add;
		}
		if (Operation != EOverriddenPropertyOperation::None)
		{
			ReadOperations.Emplace(Pair.Key, Operation);
		}
	}
	// Then under the current names (a property redirect renaming Tan to Beige moves "Tan" to "Beige")
	Generated::RedirectSubObjectPropertyPaths(ComponentClass, DecodedHeader, &DecodedLevel.HeaderOverrides);
	for (const TPair<FEntityMetaDataRecordPath, EOverriddenPropertyOperation>& Read : ReadOperations)
	{
		OwnEntries.OperationsByPath.Add(Generated::RedirectSubObjectPropertyPath(ComponentClass, DecodedHeader, Read.Key), Read.Value);
	}
	// The flag only says something on the level's own entries: an inherited entry's is the parent level's
	for (TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : DecodedHeader.SubObjects)
	{
		Pair.Value.bValuesOnly = Pair.Value.bValuesOnly && OwnEntries.OperationsByPath.Contains(Pair.Key);
	}
}

/**
 * Pass 1, step 3: each values-only entry (Modified in OwnEntries.OperationsByPath) names the subobject loading now puts in its field; the
 * entries whose saved values loading drops go to OwnEntries.SubObjectValuesDroppedOnLoad and leave OwnEntries.OperationsByPath.
 *
 * Why: a values-only entry names the subobject its values were saved for, but loading does not read that reference (the save writes none,
 * the field is instanced from the owner's archetype). The field gets the subobject instancing gives it now
 * (FindSubObjectInstancedFromArchetype), and the values reach it only if it is still the subobject they were saved for (loading reads them
 * into the subobject of that outer chain and name, RecordLoadingRules::KeepsValuesSavedFor).
 *
 * Example: Truck_1 saved Color = Red for TanWrapper_0 ("Tan": values only, [TanWrapper_0]).
 *   - P_Truck unchanged: loading gives TanWrapper_0 with Red. The entry stays, the values are kept.
 *   - P_Truck has since replaced its wrapper by GoldWrapper_0 (Color = Gold): loading gives GoldWrapper_0 with Gold, and Red is lost. The
 *     entry becomes [GoldWrapper_0] of class material_gold, and "Tan" goes to SubObjectValuesDroppedOnLoad (RestoreParentValues puts Gold
 *     back once the payload is decoded).
 *   - P_Truck has since emptied Tan: loading leaves Tan empty (TanWrapper_0 loads, referenced by nothing). The entry "Tan", the entries
 *     under it and their values are removed (RemoveEntriesAtAndUnder).
 *   - The same name under another outer is another object. Shape: a component's field Detail holds an object, whose field Noise holds
 *     another object; a class default that nests the Noise initializer inside the Detail initializer gives that Noise the component as its
 *     outer, not the Detail (Verse does this):
 *       - an instance changes a value of the Noise it inherits from its prefab, the one directly under the component: it saves values only,
 *         for that Noise;
 *       - the prefab then replaces that Noise by a new object of the same name, created inside Detail;
 *       - loading gives the instance's Detail.Noise a copy of the prefab's new Noise; the instance's saved value goes to the old Noise under
 *         the component, which nothing references, and is lost;
 *       - the entry is renamed to the new Noise (its name chain now starts with Detail's name), and "Detail.Noise" goes to
 *         SubObjectValuesDroppedOnLoad: the record gives the prefab's value, as loading does.
 *     Measured against loading by the parity test Parity.NestedSubObjectsNameChain.
 */
void FComponentLevelDecoder::ResolveValuesOnlyEntries()
{
	FEntityMetaDataComponentHeader& DecodedHeader = *DecodedLevel.Header;
	TArray<FEntityMetaDataRecordPath> ValuesOnlyPaths;
	for (const TPair<FEntityMetaDataRecordPath, EOverriddenPropertyOperation>& OwnOperation : OwnEntries.OperationsByPath)
	{
		if (OwnOperation.Value == EOverriddenPropertyOperation::Modified)
		{
			ValuesOnlyPaths.Add(OwnOperation.Key);
		}
	}
	// The common case: the level saved no values-only entry
	if (ValuesOnlyPaths.IsEmpty())
	{
		return;
	}
	// Shallow first: owners before the subobjects under them ("Tan" before "Tan.Dirt"). A nested entry's subobject is found under its owner's
	// entry, which must already name its final subobject. Paths of one depth in text order, so that the order never depends on the map's order
	Algo::Sort(ValuesOnlyPaths, &FEntityMetaDataRecordPath::LessByDepthThenText);
	Record::Private::FConvertContext Context
	{
		.ComponentClass = ComponentClass,
		.ParentHeader = ParentHeader,
		.ParentType = nullptr,
		.ParentMemory = nullptr,
		.Header = DecodedHeader,
		.OutNewSubObjects = nullptr,
	};
	Context.ParentPropertyPathsBySubObjectNameChainKey = Record::Private::IndexBySubObjectNameChainKeys(ParentHeader);
	// The component continues the parent level's component (FindPathArchetype): the outer the archetype search of its direct subobjects
	// starts from
	Record::Private::FPayloadArchetype Root;
	Root.Source.Emplace<Record::Private::FPayloadArchetype::FParentLevel>();
	Context.ArchetypesBySubObjectNameChainKey.Add(FString(), Root);
	// Removes the entry at InPath and every entry under it, with their classes and the level's operations on them: the payload then has no
	// field for them, and their saved values are dropped when it is decoded (the payload is read by field name)
	auto RemoveEntriesAtAndUnder = [&DecodedHeader, this](const FEntityMetaDataRecordPath& InPath)
	{
		for (auto It = DecodedHeader.SubObjects.CreateIterator(); It; ++It)
		{
			if (It->Key.IsAtOrUnder(InPath))
			{
				UE_LOGF(LogEntity, Verbose, "Entity metadata: subobject '%ls' is not created on load: the parent level's field no longer holds a subobject.", *It->Key.ToString());
				DecodedHeader.SubObjectClasses.Remove(It->Key);
				OwnEntries.OperationsByPath.Remove(It->Key);
				OwnEntries.SubObjectValuesDroppedOnLoad.Remove(It->Key);
				It.RemoveCurrent();
			}
		}
	};
	for (const FEntityMetaDataRecordPath& ValuesOnlyPath : ValuesOnlyPaths)
	{
		FEntityMetaDataSavedComponentSubObjectEntry* Entry = DecodedHeader.SubObjects.Find(ValuesOnlyPath);
		if (Entry == nullptr)
		{
			continue;
		}
		// What the values were saved for (TanWrapper_0 at [TanWrapper_0], material_tan)
		const FName SavedFor = Entry->SubObjectName;
		const TArray<FName> SavedForNameChain = Entry->SubObjectNameChain;
		const FSoftClassPath* SavedClassPath = DecodedHeader.FindSubObjectClassPath(ValuesOnlyPath);
		const FSoftClassPath SavedClass = SavedClassPath != nullptr ? *SavedClassPath : FSoftClassPath();
		// What loading puts in the field now (GoldWrapper_0, material_gold, once P_Truck replaced its wrapper): the entry stays the level's
		// own, and names that subobject. A copy of the same name under another outer is another subobject too (P_Truck's new DirtTexture_0
		// created inside TanWrapper_0, where Truck_1 saved values for the DirtTexture_0 directly under Body)
		FEntityMetaDataSavedComponentSubObjectEntry Instanced;
		FSoftClassPath InstancedClass;
		const EArchetypeFieldSubObject InArchetype = FindSubObjectInstancedFromArchetype(ValuesOnlyPath, Context, Instanced, InstancedClass);
		// The parent level has since emptied the field (P_Truck cleared Tan): the save wrote no reference, so loading leaves the field empty,
		// and Truck_1's wrapper loads with nothing referencing it. The field holds no subobject: its entry, the entries under it and their
		// values go
		if (InArchetype == EArchetypeFieldSubObject::Empty)
		{
			RemoveEntriesAtAndUnder(ValuesOnlyPath);
			continue;
		}
		if (InArchetype == EArchetypeFieldSubObject::Found && (Instanced.SubObjectName != SavedFor || Instanced.SubObjectNameChain != SavedForNameChain || InstancedClass != SavedClass))
		{
			DecodedHeader.SubObjectClasses.Add(ValuesOnlyPath, InstancedClass);
			Entry->SubObjectName = Instanced.SubObjectName;
			Entry->SubObjectNameChain = Instanced.SubObjectNameChain;
			// The level's own entries under the path (Truck_1 replaced the texture inside TanWrapper_0) still describe its objects under
			// the old subobject, which loading no longer puts in the field (P_Truck's GoldWrapper_0 is there now). Not represented
			// @todo_sg_metadata drop those entries and their values instead, and take the parent level's under the new subobject
			for (const TPair<FEntityMetaDataRecordPath, EOverriddenPropertyOperation>& Own : OwnEntries.OperationsByPath)
			{
				if (Own.Key.IsUnder(ValuesOnlyPath))
				{
					UE_LOGF(LogEntity, Verbose, "Entity metadata: '%ls' holds this level's own '%ls', under a subobject the parent level has since replaced: not represented.", *ValuesOnlyPath.ToString(), *Own.Key.ToString());
					DecodedLevel.bNotRepresentable = true;
					break;
				}
			}
		}
		// The values reach the field's subobject only if it is the one they were saved for (same outer chain and name), and its class still
		// exists: else loading does not create that subobject, or orphans it, and drops its values
		if (!RecordLoadingRules::KeepsValuesSavedFor(SavedForNameChain, SavedClass, Entry->SubObjectNameChain))
		{
			OwnEntries.SubObjectValuesDroppedOnLoad.Add(ValuesOnlyPath, SavedFor);
			OwnEntries.OperationsByPath.Remove(ValuesOnlyPath);
		}
	}
}

/**
 * Pass 2: the level's payload (DecodedLevel.Payload, DecodedLevel.PayloadOverrides): its delta applied over the parent level's payload
 * converted to this level's struct (PayloadParent, ConvertPayload: each subobject starts from the subobject it continues).
 *
 * Example: Truck_1's TanWrapper_0 starts from P_Truck's TanWrapper_0 (Color = Brown); Truck_1's delta then sets Color = Red.
 *
 * @return False when the parent level's payload cannot be converted (a class missing), or the payload bytes are unreadable.
 */
bool FComponentLevelDecoder::DecodePayload()
{
	if (!Record::ConvertPayload(ComponentClass, &ParentHeader, ParentPayload, DecodedLevel.Header.GetPtrOrNull(), PayloadParent, &DecodedLevel.NewSubObjects))
	{
		ErrorText = TEXT("the parent level's values cannot be converted to this level's subobjects (a class is missing)");
		return false;
	}
	DecodedLevel.Payload.InitializeAs(PayloadParent.GetScriptStruct());
	return Record::DecodeStructDelta(*PayloadParent.GetScriptStruct(), PayloadParent.GetMemory(), PayloadBytes, Tables, DecodedLevel.Payload.GetMutableMemory(), DecodedLevel.PayloadOverrides, &ErrorText);
}

/**
 * Pass 3: what loading does beyond reading the saved values.
 *
 * Steps, in this order:
 *   1. CheckNewSubObjectDefaults: a subobject new at this level gets the subobjects of its class defaults; one the header has no entry for
 *      makes the level not representable.
 *   2. RestoreParentValues: values saved for a subobject loading no longer puts in their field are dropped.
 *   3. RemoveUnlistedElements: inherited array elements the level's list no longer holds are not subobjects of the level.
 *   4. ShareValuesOfOneObject: paths naming one subobject once loaded show the same values.
 *   5. ApplyMaterialPathFallback: what the wrappers' PostLoad does to the values loaded into them.
 *
 * @return False when an inherited element cannot be removed (ConvertPayload fails), or two subobjects of one name are not one once loaded.
 */
bool FComponentLevelDecoder::ApplyLoadingFixes()
{
	CheckNewSubObjectDefaults();
	RestoreParentValues();
	if (!RemoveUnlistedElements(ComponentClass, OwnEntries.OperationsByPath, DecodedLevel))
	{
		ErrorText = TEXT("the inherited array elements the level no longer lists cannot be removed (a class is missing)");
		return false;
	}
	if (!ShareValuesOfOneObject(OwnEntries.OperationsByPath, DecodedLevel, ErrorText))
	{
		return false;
	}
	// Then what the wrappers' PostLoad does to the values loaded into them
	RecordLoadingRules::ApplyMaterialPathFallback(DecodedLevel);
	checkSlow(DecodedLevel.Header->HasClassOfEveryEntry());
	return true;
}

/**
 * Pass 3, step 1: sets DecodedLevel.bNotRepresentable when a subobject new at this level (DecodedLevel.NewSubObjects: it starts from its
 * class defaults) gets, on load, a subobject the header has no entry for.
 *
 * When it finds something: only after a later change. At save, the capture sees the live subobjects and writes an entry for each. Later:
 *   - the subobject's class gains a default subobject;
 *   - the parent level renames an array element away, so the kept element starts from its class defaults (Parity.ArrayElementStandIn).
 *
 * Why: instancing gives a new subobject its class default object's subobjects in every field the level did not save
 * (RecordLoadingRules::HasClassDefaultSubObject). The metadata has no description of such a subobject.
 *
 * Per field of each new subobject:
 *   - a single field: missing when the class defaults hold a subobject there and the header has no entry at that path;
 *   - an array field: missing when the decoded list holds a class-defaults element without an entry. The decoded list is the class
 *     defaults' unless the level saved it whole (its elements are then the level's).
 *
 * Edge case: the array list is read even when the header has no entry under the field. A list saved empty holds no class-defaults element
 * (loading gives an empty array: represented); an unsaved list holds the class defaults' elements, which have no entry.
 *
 * Example: Truck_1 put a new wrapper RedWrapper_0 in Tan, and material_red's class defaults have since gained a texture DirtTexture in their
 * field Dirt: without an entry at "Tan.Dirt", Truck_1's Body is not representable.
 */
void FComponentLevelDecoder::CheckNewSubObjectDefaults()
{
	const FEntityMetaDataComponentHeader& DecodedHeader = *DecodedLevel.Header;
	for (const FEntityMetaDataRecordPath& NewPath : DecodedLevel.NewSubObjects)
	{
		const UClass* Class = DecodedHeader.FindSubObjectClass(NewPath);
		if (Class == nullptr)
		{
			continue;
		}
		for (const FProperty* Field : Generated::GetSubObjectFieldsOf(ComponentClass, *Class, NewPath))
		{
			// An entry at the field itself, or at one of its elements, directly under the new subobject
			const FName FieldName = Field->GetFName();
			const int32 Depth = NewPath.Num();
			const bool bHasEntry = Algo::AnyOf(DecodedHeader.SubObjects, [&NewPath, FieldName, Depth](const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair)
			{
				const FEntityMetaDataRecordPath& Key = Pair.Key;
				return Key.Num() > Depth && Key.IsUnder(NewPath) && Key[Depth].Field == FieldName && (Key[Depth].IsElement() || Key.Num() == Depth + 1);
			});
			bool bMissing = !bHasEntry && RecordLoadingRules::HasClassDefaultSubObject(*Class, *Field);
			const FArrayProperty* Array = CastField<FArrayProperty>(Field);
			const TArray<FName>* List = Array != nullptr ? FindElementList(DecodedLevel.Payload, NewPath, Field->GetFName()) : nullptr;
			if (List != nullptr)
			{
				TArray<FName> DefaultElements;
				RecordLoadingRules::GetClassDefaultElements(*Class, *Array, DefaultElements);
				bMissing = Algo::AnyOf(DefaultElements, [List, NewPath, Field, &DecodedHeader](FName Element)
				{
					return List->Contains(Element) && !DecodedHeader.SubObjects.Contains(NewPath.Join(Field->GetFName(), Element));
				});
			}
			if (bMissing)
			{
				UE_LOGF(LogEntity, Verbose, "Entity metadata: '%ls' of '%ls' starts from its class defaults, whose '%ls' the level does not hold: not represented.", *NewPath.ToString(), *ComponentName.ToString(), *Field->GetName());
				DecodedLevel.bNotRepresentable = true;
			}
		}
	}
}

/**
 * Pass 3, step 2: puts back the parent level's values at each path of OwnEntries.SubObjectValuesDroppedOnLoad (ResolveValuesOnlyEntries):
 * values the level saved for a subobject loading no longer puts in the field, which loading drops.
 *
 * Why after the payload decode: the engine decodes the level's payload delta whole (DecodeStructDelta, through the override system) and
 * cannot skip one subobject's values, so they are read, then replaced.
 *
 * Example: Truck_1 saved Color = Red for TanWrapper_0, and P_Truck's Tan now holds GoldWrapper_0: the decoded Tan.Color is Red, and is put
 * back to Gold, as loading gives.
 */
void FComponentLevelDecoder::RestoreParentValues()
{
	for (const TPair<FEntityMetaDataRecordPath, FName>& Dropped : OwnEntries.SubObjectValuesDroppedOnLoad)
	{
		const FEntityMetaDataRecordPath& Path = Dropped.Key;
		const UScriptStruct* GeneratedStruct = nullptr;
		void* Value = const_cast<void*>(Record::Private::FindValueAtPath(*DecodedLevel.Payload.GetScriptStruct(), DecodedLevel.Payload.GetMemory(), Path, GeneratedStruct));
		const UScriptStruct* ParentGeneratedStruct = nullptr;
		const void* ParentValue = Record::Private::FindValueAtPath(*PayloadParent.GetScriptStruct(), PayloadParent.GetMemory(), Path, ParentGeneratedStruct);
		if (Value != nullptr && ParentValue != nullptr && GeneratedStruct == ParentGeneratedStruct)
		{
			UE_LOGF(LogEntity, Verbose, "Entity metadata: values saved for '%ls' at '%ls' are dropped: the level resolves to another object there, or that object's class no longer exists.", *Dropped.Value.ToString(), *Path.ToString());
			GeneratedStruct->CopyScriptStruct(Value, ParentValue);
			RemoveOperationsAt(*DecodedLevel.Payload.GetScriptStruct(), Path, DecodedLevel.PayloadOverrides);
		}
	}
}

/** Gives InError to the caller when it asked for the reason of a failure (OutError not null). */
static void SetError(FString* OutError, FString&& InError)
{
	if (OutError != nullptr)
	{
		*OutError = MoveTemp(InError);
	}
}

} // namespace

bool Record::EncodeComponentLevel(const UClass& InComponentClass, const FComponentLevel& InParentComponentLevel, FComponentLevel& InOutComponentLevel, FRecordTables& InOutTables, FEntityMetaDataSavedComponentLevel& OutSaved, FString* OutError)
{
	const UScriptStruct* HeaderStruct = Generated::GetHeaderStruct();
	FEntityMetaDataComponentHeader* Header = InOutComponentLevel.Header.GetPtrOrNull();
	const FEntityMetaDataComponentHeader* ParentHeader = InParentComponentLevel.Header.GetPtrOrNull();
	if (!ensure(Header != nullptr && ParentHeader != nullptr && InOutComponentLevel.Payload.IsValid()))
	{
		SetError(OutError, TEXT("the level or its parent level has no header or no values"));
		return false;
	}
	SetHeaderEntryOperations(*ParentHeader, InOutComponentLevel);

	// The saved part of the folded headers: the classes are not in the bytes. The delta parent has no unrecorded saved values, as the
	// reader's (GetHeaderDeltaParent): the list is the level's own, written whole by its Replace (CaptureComponentLevel) or not at all
	TOptional<FEntityMetaDataSavedComponentHeader> DeltaParentStorage;
	const FEntityMetaDataSavedComponentHeader& DeltaParent = GetHeaderDeltaParent(*ParentHeader, DeltaParentStorage);
	if (!EncodeStructDelta(*HeaderStruct, static_cast<FEntityMetaDataSavedComponentHeader*>(Header), &DeltaParent, InOutComponentLevel.HeaderOverrides, InOutTables, OutSaved.Header.Bytes, OutError))
	{
		return false;
	}
	FInstancedStruct PayloadParent;
	if (!ConvertPayload(InComponentClass, ParentHeader, InParentComponentLevel.Payload, Header, PayloadParent) || !ensure(PayloadParent.GetScriptStruct() == InOutComponentLevel.Payload.GetScriptStruct()))
	{
		SetError(OutError, TEXT("the parent level's values cannot be converted to this level's subobjects (a class is missing)"));
		return false;
	}
	return EncodeStructDelta(*InOutComponentLevel.Payload.GetScriptStruct(), InOutComponentLevel.Payload.GetMutableMemory(), PayloadParent.GetMemory(), InOutComponentLevel.PayloadOverrides, InOutTables, OutSaved.Payload.Bytes, OutError);
}

bool Record::DecodeComponentLevel(const UClass& InComponentClass, TConstArrayView<uint8> InHeaderBytes, TConstArrayView<uint8> InPayloadBytes, const FComponentLevel& InParentComponentLevel, const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, EInheritedSubObjectClasses InInheritedClasses, const FRecordTables& InTables, FComponentLevel& OutDecodedComponentLevel, FString* OutError)
{
	return DecodeComponentLevel(InComponentClass, InHeaderBytes, InPayloadBytes, InParentComponentLevel.Header.GetPtrOrNull(), InParentComponentLevel.Payload, InExportClasses, InComponentName, InInheritedClasses, InTables, OutDecodedComponentLevel, OutError);
}

bool Record::ApplyExportSubObjectClasses(const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, FEntityMetaDataComponentHeader& InOutHeader, bool& bOutNotRepresentable)
{
	bool bChanged = false;
	bOutNotRepresentable = false;
	for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : InOutHeader.SubObjects)
	{
		// The class loading creates the subobject at the entry's path with, from its export (none when loading drops it)
		const TOptional<FSoftClassPath> SavedClass = FindSubObjectExportClassPathOnLoad(InExportClasses, InComponentName, Pair.Value.SubObjectNameChain);
		const FSoftClassPath* CurrentClassPath = InOutHeader.FindSubObjectClassPath(Pair.Key);
		const FSoftClassPath CurrentClass = CurrentClassPath != nullptr ? *CurrentClassPath : FSoftClassPath();
		if (!SavedClass.IsSet() || SavedClass->IsNull() || *SavedClass == CurrentClass)
		{
			continue;
		}
		// Loading creates the subobject with the class the package saved, not the parent level's current class
		// (KEB_InstanceSubObjectKeepsSavedClass). SubObjectClasses.Add replaces the class at that path; it never adds a second entry.
		const UClass* SavedClassInMemory = Generated::FindClassOfPath(*SavedClass);
		if (SavedClassInMemory == nullptr)
		{
			// A saved class that is not in memory, looked for after class redirects:
			//   - its package is not on disk (renamed without a redirect, deleted; a Verse class, whose package is never on disk, is in memory
			//     whenever it exists) or a redirect removes it: the header's class is kept. Loading cannot create the subobject with it and
			//     instances the field from the owner's archetype instead (measured: Parity.SubObjectClassRename, NoClassRedirect);
			//   - its package is on disk (a Blueprint class not loaded yet): loading would load the class and create the subobject with it,
			//     whose values the record cannot read without loading it, so the level is not represented. Told as for a component's class
			//     (RecordLoadingRules::IsComponentDroppedOnLoad)
			FTopLevelAssetPath SavedClassPathOnLoad;
			Generated::FindClassFollowingRedirects(SavedClass->GetAssetPath(), SavedClassPathOnLoad);
			if (!SavedClassPathOnLoad.IsNull() && !RecordLoadingRules::IsComponentDroppedOnLoad(SavedClassPathOnLoad))
			{
				UE_LOGF(LogEntity, Verbose, "Entity metadata: '%ls' of '%ls' was saved with the class '%ls', which is not in memory and whose package is on disk: loading would load it, the level is not represented.", *Pair.Key.ToString(), *InComponentName.ToString(), *SavedClassPathOnLoad.ToString());
				bOutNotRepresentable = true;
			}
			continue;
		}
		if (RecordLoadingRules::KeepsExportSubObjectClass(SavedClassInMemory, InOutHeader.FindSubObjectClass(Pair.Key)))
		{
			UE_LOGF(LogEntity, Verbose, "Entity metadata: '%ls' of '%ls' keeps the class its package saved it with, '%ls', over '%ls'.", *Pair.Key.ToString(), *InComponentName.ToString(), *SavedClass->ToString(), *CurrentClass.ToString());
			InOutHeader.SubObjectClasses.Add(Pair.Key, *SavedClass);
			bChanged = true;
		}
	}
	return bChanged;
}

bool Record::KeepsAnyExportSubObjectClass(const FEntityMetaDataComponentHeader& InHeader, const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName)
{
	FEntityMetaDataComponentHeader Copy = InHeader;
	bool bNotRepresentable = false;
	const bool bChanged = ApplyExportSubObjectClasses(InExportClasses, InComponentName, Copy, bNotRepresentable);
	return bChanged || bNotRepresentable;
}

bool Record::DecodeComponentLevel(const UClass& InComponentClass, TConstArrayView<uint8> InHeaderBytes, TConstArrayView<uint8> InPayloadBytes, const FEntityMetaDataComponentHeader* InParentHeader, const FInstancedStruct& InParentPayload, const FEntityMetaDataExportClasses& InExportClasses, FName InComponentName, EInheritedSubObjectClasses InInheritedClasses, const FRecordTables& InTables, FComponentLevel& OutDecodedComponentLevel, FString* OutError)
{
	OutDecodedComponentLevel = FComponentLevel();
	if (InParentHeader == nullptr)
	{
		SetError(OutError, TEXT("the parent level has no header"));
		return false;
	}
	FComponentLevelDecoder Decoder(InComponentClass, InHeaderBytes, InPayloadBytes, *InParentHeader, InParentPayload, InExportClasses, InComponentName, InInheritedClasses, InTables, OutDecodedComponentLevel);
	auto Fail = [&Decoder, OutError]() { SetError(OutError, FString(Decoder.GetErrorText())); return false; };

	// Pass 1: which subobject, of which class, is at each subobject property path (the payload's struct depends on it)
	if (!Decoder.DecodeHeader())
	{
		return Fail();
	}

	// Pass 2: the values: the parent level's values with this level's delta applied
	if (!Decoder.DecodePayload())
	{
		return Fail();
	}

	// Pass 3: what loading does beyond reading the saved values
	if (!Decoder.ApplyLoadingFixes())
	{
		return Fail();
	}
	return true;
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
