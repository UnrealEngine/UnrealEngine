// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/Write/EntityMetaDataCaptureComponentLevel.h"

#if WITH_EDITORONLY_DATA

#include "MetaData/Record/EntityMetaDataComponentLevel.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"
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
#include "MetaData/Write/EntityMetaDataCaptureComponentLevelPrivate.h"

namespace UE::EntityMetaData
{

using Record::Private::CopyFieldValue;
using Record::Private::FindOrAddChild;
using Record::Private::GetArrayElements;
using Record::Private::GetElementListName;
using Record::Private::IsElementSubObject;
using Record::Private::MarkModified;

static const FProperty* FindPropertyOfNode(const UStruct& InStruct, const FOverriddenPropertyNodeID& InID)
{
	for (TFieldIterator<FProperty> It(&InStruct); It; ++It)
	{
		if (FOverriddenPropertyNodeID(*It) == InID)
		{
			return *It;
		}
	}
	return nullptr;
}

/** Collapses InOutNode (a struct property's node) to Replace when its struct is natively serialized: such a value is only written whole. */
static void CollapseNativeStructNode(const UScriptStruct& InStruct, FOverriddenPropertyNode& InOutNode)
{
	if (InStruct.UseNativeSerialization())
	{
		InOutNode.GetSubPropertyNodes().Reset();
		if (InOutNode.GetOperation() != EOverriddenPropertyOperation::None)
		{
			InOutNode.SetOperation(EOverriddenPropertyOperation::Replace);
		}
		return;
	}
	for (FOverriddenPropertyNode& SubNode : InOutNode.GetSubPropertyNodes())
	{
		const FStructProperty* Member = CastField<FStructProperty>(FindPropertyOfNode(InStruct, SubNode.GetNodeID()));
		if (Member != nullptr && Member->Struct != nullptr)
		{
			CollapseNativeStructNode(*Member->Struct, SubNode);
		}
	}
}

/**
 * Copies InSourceOverrideNode (the operations of a source object's property of InGeneratedField's type) under InOutParent, a node of
 * OutGeneratedOverrides, as InGeneratedField's node.
 */
static void CopyFieldOperations(const FOverriddenPropertyNode& InSourceOverrideNode, const FProperty& InGeneratedField, FOverriddenPropertySet& OutGeneratedOverrides, FOverriddenPropertyNode& InOutParent)
{
	MarkModified(InOutParent);
	FOverriddenPropertyNode* Node = Record::CopyOperationTree(InSourceOverrideNode, FOverriddenPropertyNodeID(&InGeneratedField), OutGeneratedOverrides, InOutParent);
	const FStructProperty* StructField = CastField<FStructProperty>(&InGeneratedField);
	if (Node != nullptr && StructField != nullptr && StructField->Struct != nullptr)
	{
		CollapseNativeStructNode(*StructField->Struct, *Node);
	}
}

/**
 * Whether the capture takes InObjectOverrides' object as saved whole: its override root is Replace (the save then writes every property), or
 * it has no override set.
 *
 * Edge case: an object with no override set is NOT saved whole by the engine: without a set the save runs without overridable serialization
 * and writes only the properties that differ from the archetype's. The capture still takes it as whole, and marks the level not
 * representable where it meets one (CaptureComponentLevelImpl, CaptureSubObjects).
 */
static bool IsOverriddenWhole(const FOverriddenPropertySet* InObjectOverrides)
{
	return InObjectOverrides == nullptr || InObjectOverrides->GetRootOverriddenPropertyNode().GetOperation() == EOverriddenPropertyOperation::Replace;
}

/**
 * Whether InProperty never inherits from the archetype under overridable serialization (CPF_ExperimentalAlwaysOverriden): the engine
 * answers Replace for it whatever its override node holds (FOverriddenPropertySet::GetOverriddenPropertyOperation), so an object saved as a
 * delta writes it whole, while its override set need not hold any operation on it (the override system skips such a property when it
 * records changes, and does not restore a Replace on it).
 *
 * Example: a mesh component's CachedLocalBounds is written by every level's save, though no level's override set has a node for it.
 */
static bool IsAlwaysOverridden(const FProperty& InProperty)
{
	return InProperty.HasAnyPropertyFlags(CPF_ExperimentalAlwaysOverriden);
}

/**
 * The names of InObject's outer chain under its component, from the component's direct inner down to InObject
 * (FEntityMetaDataSavedComponentSubObjectEntry::SubObjectNameChain); empty when no outer is a component.
 */
static TArray<FName> GetSubObjectNameChain(const UObject& InObject)
{
	TArray<FName> Names;
	for (const UObject* Current = &InObject; Current != nullptr && !Current->IsA<UPackage>(); Current = Current->GetOuter())
	{
		if (Current != &InObject && Current->IsA<verse::component>())
		{
			Algo::Reverse(Names);
			return Names;
		}
		Names.Add(Current->GetFName());
	}
	return {};
}

/**
 * The entry added (or replaced) in OutHeader at InSubObjectPropertyPath for the captured subobject InSubObject.
 *
 * Results, on the entry:
 *   - its class (FEntityMetaDataComponentHeader::SubObjectClasses);
 *   - SubObjectName;
 *   - SubObjectNameChain: its outer chain under the component.
 */
static FEntityMetaDataSavedComponentSubObjectEntry& AddCapturedEntry(const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const UObject& InSubObject, FEntityMetaDataComponentHeader& OutHeader)
{
	FEntityMetaDataSavedComponentSubObjectEntry& Entry = OutHeader.SubObjects.Add(InSubObjectPropertyPath);
	OutHeader.SubObjectClasses.Add(InSubObjectPropertyPath, FSoftClassPath(InSubObject.GetClass()));
	Entry.SubObjectName = InSubObject.GetFName();
	Entry.SubObjectNameChain = GetSubObjectNameChain(InSubObject);
	return Entry;
}

/** Whether InObject's own override set holds a value operation on a property that is not one of its subobject fields. */
static bool HasOwnValueOperations(const UObject& InObject, const FOverriddenPropertySet* InOverrides)
{
	if (IsOverriddenWhole(InOverrides))
	{
		return true;
	}
	for (const FOverriddenPropertyNode& Node : InOverrides->GetRootOverriddenPropertyNode().GetSubPropertyNodes())
	{
		const FProperty* Property = FindPropertyOfNode(*InObject.GetClass(), Node.GetNodeID());
		if (Record::Private::HasValueOperation(&Node) && (Property == nullptr || (!Generated::IsSubObjectField(*InObject.GetClass(), *Property) && !Generated::IsSubObjectArrayField(*InObject.GetClass(), *Property))))
		{
			return true;
		}
	}
	return false;
}

namespace Record
{

/** The subobject captured at a subobject property path, and whether its values are only the parent level's (the level holds none of its own). */
struct FCapturedSubObject
{
	const UObject* Object = nullptr;
	bool bInherited = false;
};

/** The subobjects CaptureSubObjects captured, by subobject property path, for CaptureValue to read the same ones. */
using FCapturedSubObjects = TMap<FEntityMetaDataRecordPath, FCapturedSubObject>;

/** The node of a component's or subobject's value in a payload's override set, made on demand. */
using FNodeGetter = TFunctionRef<FOverriddenPropertyNode&()>;

} // namespace Record

/** The element named InName of the array InArray of InOwner's archetype, or null. */
static const UObject* FindArchetypeElement(const UObject& InOwner, const FArrayProperty& InArray, FName InName)
{
	const UObject* Archetype = InOwner.GetArchetype();
	if (Archetype == nullptr || InArray.GetOwnerStruct() == nullptr || !Archetype->GetClass()->IsChildOf(InArray.GetOwnerStruct()))
	{
		return nullptr;
	}
	for (const UObject* Element : GetArrayElements(*Archetype, InArray))
	{
		if (Element != nullptr && Element->GetFName() == InName)
		{
			return Element;
		}
	}
	return nullptr;
}

/** The subobject the single field InProperty of InOwner's archetype holds, or null. */
static const UObject* FindArchetypeFieldObject(const UObject& InOwner, const FObjectProperty& InProperty)
{
	const UObject* Archetype = InOwner.GetArchetype();
	const UStruct* PropertyOwner = InProperty.GetOwnerStruct();
	return Archetype != nullptr && PropertyOwner != nullptr && Archetype->GetClass()->IsChildOf(PropertyOwner) ? InProperty.GetObjectPropertyValue_InContainer(Archetype) : nullptr;
}

namespace
{

/**
 * One recorded subobject field of the object CaptureSubObjects walks (its owner: the component or one of its subobjects), and whether this
 * level saves the field.
 *
 * A field is a property on one object: the property Tan belongs to the mesh component class, the field is Body's Tan. Only a property
 * holding a subobject or an array of subobjects makes a field here (Generated::GetSubObjectFieldsOf), never a regular property.
 *
 * Two facts decide what the level holds:
 *   - whether this level saves every value of the owner (bLevelSavesWholeOwner);
 *   - whether this level saves the field itself, the reference or the element list (IsSavedByLevel).
 */
struct FSubObjectField
{
	const UObject& Owner;
	const FProperty& Property;
	/**
	 * This level saves every value of the owner, in either of two ways:
	 *   - the owner's own save is whole (a Replace root; also taken so with no override set, see IsOverriddenWhole; a component added at
	 *     this level is not: it has an empty
	 *     override set of its own);
	 *   - the field pointing to the owner, or to one of its outers, is saved by this level: the owner is this level's own object
	 *     (CaptureSubObjects's bInLevelSavesWholeOwner).
	 */
	bool bLevelSavesWholeOwner = false;
	/**
	 * The owner's override set overrides the field itself:
	 *   - for an array: any value operation on the list;
	 *   - for a single field: the reference recorded as set (Replace or Add), whatever the field holds (an object saved as a delta writes only
	 *     its overridden properties). Modified does not count: it says values inside the subobject changed, not the reference.
	 */
	bool bFieldOverridden = false;
	/** The owner's override node for the field; null when it has none, or when the owner is saved whole (it has no operations then). */
	const FOverriddenPropertyNode* FieldNode = nullptr;

	/** The field as an array of subobjects; null for a single subobject field. */
	const FArrayProperty* GetArrayProperty() const
	{
		return CastField<FArrayProperty>(&Property);
	}

	/**
	 * This level saves the field (the reference, or the element list): it saves every value of the owner, or overrides the field.
	 * One exception: when the owner is saved whole, a single field's reference that instancing gives is not written (the save finds the
	 * subobject identical to its template and writes only its values). DecideSubObject tells that case apart (bReferenceSaved).
	 */
	bool IsSavedByLevel() const
	{
		return bLevelSavesWholeOwner || bFieldOverridden;
	}
};

} // namespace

/**
 * The field InProperty of InOwner, as CaptureSubObjects walks it.
 *   - InOverrides: InOwner's override set; bInOwnerSavedWhole: InOwner's save is whole (IsOverriddenWhole), so no field has an operation.
 *   - bInLevelSavesWholeOwner: see CaptureSubObjects.
 */
static FSubObjectField MakeSubObjectField(const UObject& InOwner, const FProperty& InProperty, const FOverriddenPropertySet* InOverrides, bool bInOwnerSavedWhole, bool bInLevelSavesWholeOwner)
{
	FSubObjectField SubObjectField{ InOwner, InProperty };
	SubObjectField.bLevelSavesWholeOwner = bInOwnerSavedWhole || bInLevelSavesWholeOwner;
	const FOverriddenPropertyNode* FieldNode = bInOwnerSavedWhole ? nullptr : InOverrides->GetRootOverriddenPropertyNode().FindNode(FOverriddenPropertyNodeID(&InProperty));
	// An always overridden field is saved as Replace whatever its node holds (IsAlwaysOverridden)
	const bool bAlwaysOverridden = !bInOwnerSavedWhole && IsAlwaysOverridden(InProperty);
	SubObjectField.bFieldOverridden = bAlwaysOverridden || (SubObjectField.GetArrayProperty() != nullptr ? Record::Private::HasValueOperation(FieldNode) : FieldNode != nullptr && (FieldNode->GetOperation() == EOverriddenPropertyOperation::Replace || FieldNode->GetOperation() == EOverriddenPropertyOperation::Add));
	SubObjectField.FieldNode = FieldNode;
	return SubObjectField;
}

/** The subobjects InSubObjectField holds: its elements in order (null for a null element), or the single field's subobject (null when empty). */
static TArray<const UObject*> GetFieldObjects(const FSubObjectField& InSubObjectField)
{
	if (InSubObjectField.GetArrayProperty() != nullptr)
	{
		return GetArrayElements(InSubObjectField.Owner, *InSubObjectField.GetArrayProperty());
	}
	return { CastFieldChecked<FObjectProperty>(&InSubObjectField.Property)->GetObjectPropertyValue_InContainer(&InSubObjectField.Owner) };
}

namespace
{

/** What CaptureSubObjects captures for one subobject of a subobject field. */
enum class ESubObjectCapture : uint8
{
	/**
	 * Nothing, for:
	 *   - a null field or element;
	 *   - an element that is not a subobject: not under the owner's component (Record::Private::IsElementSubObject);
	 *   - a subobject the save leaves out, with no archetype subobject to replace it.
	 */
	Skip,
	/** The subobject the field holds, which the save writes. */
	FromField,
	/**
	 * The archetype's subobject, captured as a replacement for this level's subobject that the save leaves out: loading gives the field the
	 * archetype's subobject of the field (or its element of that name), so the capture records that one. The level holds no value of it.
	 */
	FromArchetype,
};

/**
 * DecideSubObject's answer for one subobject of a subobject field.
 *
 * Two separate questions, both decided by DecideSubObject (see its table):
 *   - bLevelSavesWholeSubObject: whether every value of the subobject is this level's;
 *   - bValuesOnly: whether the level saves no reference to it, only values, for the subobject instancing gives the field.
 *
 * Both hold for a subobject instancing gave a field whose owner the level saves whole. A single field captured FromField always has at
 * least one: an owner saved as a delta saves either the reference or values only.
 */
struct FSubObjectDecision
{
	ESubObjectCapture Capture = ESubObjectCapture::Skip;
	/** The subobject captured: the one the field holds (FromField) or the archetype's (FromArchetype); null for Skip. */
	const UObject* Object = nullptr;
	/**
	 * This level saves every value of the subobject (passed to its walk as bInLevelSavesWholeOwner):
	 *   - FromField: the field is saved by this level, or the element is this level's own (see DecideSubObject);
	 *   - FromArchetype: never (an archetype replacement in a field the level saves is not representable, see DecideSubObject).
	 */
	bool bLevelSavesWholeSubObject = false;
	/** FromField, single field: the level saves only values for a subobject it does not set (FEntityMetaDataSavedComponentSubObjectEntry::bValuesOnly). */
	bool bValuesOnly = false;
	/**
	 * The level does not represent what loading gives; set whatever Capture is:
	 *   - an element the package does not save, which loads as a new object;
	 *   - a single field's subobject the package does not save, in a field the level saves (DecideSubObject);
	 *   - a single field the level saves empty, where the owner's archetype holds a subobject (DecideSubObject).
	 */
	bool bNotRepresentable = false;
};

} // namespace

/**
 * What CaptureSubObjects captures for InSubObject, one subobject InSubObjectField holds (an element, or the single field's subobject),
 * decided as loading would.
 *
 * Why: the walk mirrors the loading rules (RecordLoadingRules::IsSaved, the archetype's subobject replacing one the save leaves out,
 * IsReferenceInstancedFromArchetype, IsElementInheritedFromArchetype, IsElementDefaultConstructedOnLoad).
 *
 * InSaveContext: see CaptureSubObjects.
 *
 * The cases of a single field, with the mesh component Body of Truck_1 (an instance of the prefab P_Truck), whose material slot Tan holds a
 * material wrapper:
 *
 * | Owner Body                | Field Tan, and the wrapper                            | Capture       | bLevelSavesWholeSubObject | bValuesOnly |
 * |---------------------------|-------------------------------------------------------|---------------|---------------------------|-------------|
 * | saved as a delta          | Tan overridden (Replace or Add)                       | FromField     | yes                       | no          |
 * | saved as a delta          | Tan not overridden, a value inside the wrapper edited | FromField     | no                        | yes         |
 * | saved as a delta          | Tan not overridden, nothing edited                    | FromField     | no                        | yes (1)     |
 * | saved whole, or Truck_1's | the wrapper instancing gives (P_Truck's copy)         | FromField     | yes                       | yes         |
 * | saved whole, or Truck_1's | another wrapper                                       | FromField     | yes                       | no          |
 * | any                       | Tan saved, the wrapper not saved (transient)          | none: not representable (2)                            |
 * | any                       | Tan saved empty, P_Truck's Body holds a wrapper there | none: not representable (3)                            |
 * | saved as a delta          | Tan not saved, the wrapper not saved                  | FromArchetype | no                        | no          |
 *
 * (1) CaptureSubObjects then resets it: the level writes no entry for the wrapper.
 * (2) loading gives Tan a copy of P_Truck's wrapper, which the record cannot name; Skip when P_Truck's Body holds no wrapper in Tan.
 * (3) the record would keep P_Truck's wrapper, which loading does not give; a level with a save only (a CDO is not checked).
 * "Truck_1's": the field pointing to Body, or to one of its outers, is saved by Truck_1's level (bLevelSavesWholeOwner).
 */
static FSubObjectDecision DecideSubObject(const FSubObjectField& InSubObjectField, const UObject* InSubObject, const FPackageStructuredMetadataContext* InSaveContext)
{
	FSubObjectDecision Decision;
	if (InSubObjectField.GetArrayProperty() != nullptr ? !IsElementSubObject(InSubObjectField.Owner, InSubObject) : InSubObject == nullptr)
	{
		// A null element is skipped, as one that is not a subobject, so the level reads representable. Loading reads a list the level saves
		// without defaults (FArrayProperty serialization), and FObjectProperty::PostSerializeObjectItem gives a null read into a
		// CPF_NonNullable element a new object of the element class under the holder
		// (FObjectPropertyBase::ConstructDefaultObjectValueIfNecessary, under the default CoreUObject.NonNullableBehavior), which the record
		// does not hold
		// @todo_sg_metadata set bNotRepresentable here from RecordLoadingRules::IsElementDefaultConstructedOnLoad (read without defaults when
		// the level saves the list), with a null-element case in Parity.ArrayElementStandIn. Not reachable today: no record rule records an
		// array of subobjects.
		//
		// A single field the level saves (an operation on it, or its owner saved whole) holding null, where the owner's archetype holds a
		// subobject: the level writes no header or payload operation for the field, so the record keeps the inherited subobject, while loading
		// does not give it back (it reads the saved null; what the engine then puts in a CPF_NonNullable field is not measured). The level is
		// not representable. Not checked for a CDO (no save context), which no package saves
		// @todo_sg_metadata record the cleared field (a header Remove at its path, a payload Replace on the field), use the component's
		// CaptureSubObjects result so the builder keeps the component, and pin what loading gives with a parity case in Parity.NestedSubObjects.
		if (InSubObjectField.GetArrayProperty() == nullptr && InSaveContext != nullptr && InSubObjectField.IsSavedByLevel() && FindArchetypeFieldObject(InSubObjectField.Owner, *CastFieldChecked<FObjectProperty>(&InSubObjectField.Property)) != nullptr)
		{
			UE_LOGF(LogEntity, Verbose, "Entity metadata: '%ls' of '%ls' is saved empty over a subobject of its archetype, which the record does not represent yet.", *InSubObjectField.Property.GetName(), *InSubObjectField.Owner.GetPathName());
			Decision.bNotRepresentable = true;
		}
		return Decision;
	}
	if (InSaveContext != nullptr && !RecordLoadingRules::IsSaved(*InSaveContext, *InSubObject))
	{
		const UObject* ArchetypeObject = nullptr;
		if (InSubObjectField.GetArrayProperty() != nullptr)
		{
			const UObject* ArchetypeElement = FindArchetypeElement(InSubObjectField.Owner, *InSubObjectField.GetArrayProperty(), InSubObject->GetFName());
			// Saved as a null element: read without defaults (list saved whole, or the level's own element), loading puts a new
			// object of the array's element class there, which the level does not represent
			Decision.bNotRepresentable = RecordLoadingRules::IsElementDefaultConstructedOnLoad(*InSubObjectField.GetArrayProperty(), InSubObjectField.IsSavedByLevel() || ArchetypeElement == nullptr);
			// The archetype's element of that name replaces it only when the level did not save the list: a list saved whole is
			// read without defaults, and the null stays null when loading makes no new object (abstract element class, or a
			// non-default CoreUObject.NonNullableBehavior)
			ArchetypeObject = !InSubObjectField.IsSavedByLevel() ? ArchetypeElement : nullptr;
		}
		else
		{
			ArchetypeObject = FindArchetypeFieldObject(InSubObjectField.Owner, *CastFieldChecked<FObjectProperty>(&InSubObjectField.Property));
		}
		if (ArchetypeObject != nullptr && InSubObjectField.IsSavedByLevel())
		{
			// Only a single field gets here (an element's archetype replacement needs a list the level did not save).
			//   - the level saves the field (an operation on it, its owner set at this level, or its owner saved whole) without the subobject;
			//   - loading gives the field the subobject its owner's archetype holds there;
			//   - a record cannot name an object its package does not save: the level is not representable, and its readers return
			//     Unavailable.
			// Example: Truck_1 is an instance of prefab P_Truck in map M:
			//   - code puts a new transient material wrapper in the slot Tan of Truck_1's mesh component Body (Tan recorded as Replace);
			//   - M's save writes Tan as null, and loading gives Tan a copy of the wrapper P_Truck's Body holds there;
			//   - so Body is not representable at Truck_1's level.
			// @todo_sg_metadata represent it: a saved flag on the header entry saying its package does not save the subobject, read as the
			// subobject loading instances in that field from the owner's archetype (the parent level's entry at that path, or the class
			// defaults' subobject when the owner is new at this level).
			Decision.bNotRepresentable = true;
			return Decision;
		}
		// A single field the level saves, holding a subobject the package does not save, where the owner's archetype holds none, is skipped
		// as representable, the field read as empty. Loading reads the saved null, and for a CPF_NonNullable field the engine may then make a
		// new object of the field's class (FObjectProperty::PostSerializeObjectItem), which the record does not hold
		// @todo_sg_metadata mark bNotRepresentable here when the field is CPF_NonNullable and loading default-constructs it (a single-field
		// twin of RecordLoadingRules::IsElementDefaultConstructedOnLoad), pinned by a new probe in Probes/EntityMetaDataEngineBehaviorProbesTest.cpp.
		// Not reachable today: only code putting a transient subobject in a field whose archetype field is empty gets here; Verse slots hold a
		// wrapper the package saves.
		if (ArchetypeObject != nullptr)
		{
			// The level does not save the field: loading gives it the subobject instancing gives, the archetype's
			Decision.Capture = ESubObjectCapture::FromArchetype;
			Decision.Object = ArchetypeObject;
		}
		return Decision;
	}
	Decision.Capture = ESubObjectCapture::FromField;
	Decision.Object = InSubObject;
	if (InSubObjectField.GetArrayProperty() != nullptr)
	{
		// An element created by this level is held by the level with everything under it. Inherited (its values continue the parent level's
		// element of its name):
		//   - an element derived from an element of the owner's archetype (IsElementInheritedFromArchetype);
		//   - in a list the level does not replace, an element the override system does not mark Add: instancing gives it from the
		//     archetype's element (FArrayProperty::InstanceSubobjects tests the archetype only for elements marked Add). This covers an
		//     element whose outer is not the owner (a Verse-nested element, outered to the component), which the archetype test misses.
		const FOverriddenPropertyNode* ElementNode = InSubObjectField.FieldNode != nullptr ? InSubObjectField.FieldNode->FindNode(FOverriddenPropertyNodeID(InSubObject)) : nullptr;
		const bool bListReplaced = (InSubObjectField.FieldNode != nullptr && InSubObjectField.FieldNode->GetOperation() == EOverriddenPropertyOperation::Replace) || IsAlwaysOverridden(InSubObjectField.Property);
		const bool bMarkedAdd = ElementNode != nullptr && ElementNode->GetOperation() == EOverriddenPropertyOperation::Add;
		const bool bInherited = RecordLoadingRules::IsElementInheritedFromArchetype(InSubObjectField.Owner, *InSubObject) || (!bListReplaced && !bMarkedAdd);
		Decision.bLevelSavesWholeSubObject = InSubObjectField.bLevelSavesWholeOwner || !bInherited;
		return Decision;
	}
	// The level saves the reference when the override system recorded it as set, or when it saves the owner whole, except a reference
	// instancing gives. An owner set at this level (it or one of its outers new in this level) follows the same rule: a field holding the
	// subobject instancing gave is not saved, so loading instances it from the class default of the moment
	Decision.bLevelSavesWholeSubObject = InSubObjectField.IsSavedByLevel();
	const bool bInstancedHere = !InSubObjectField.bFieldOverridden && RecordLoadingRules::IsReferenceInstancedFromArchetype(InSubObjectField.Owner, *CastFieldChecked<FObjectProperty>(&InSubObjectField.Property), *InSubObject);
	const bool bReferenceSaved = InSubObjectField.bLevelSavesWholeOwner ? !bInstancedHere : InSubObjectField.bFieldOverridden;
	// Values only: the level saves no reference, so what it saved for the subobject is values, for the subobject instancing gives the field
	Decision.bValuesOnly = !bReferenceSaved;
	checkSlow(Decision.bLevelSavesWholeSubObject || Decision.bValuesOnly);
	return Decision;
}

/**
 * Adds the header entries of InOwner's recorded subobjects, recursively. See CaptureComponentLevel for the operations.
 *
 * Results:
 *   - returns whether this level saved values in or under InOwner: the caller's reason to give InOwner's entry an Add (unused at the
 *     component, which has no entry);
 *   - sets bOutNotRepresentable (never clears it; any call of the walk can set it, and the walk goes on) when:
 *     - an element the package does not save loads as a new object the level does not represent
 *       (RecordLoadingRules::IsElementDefaultConstructedOnLoad);
 *     - a single field the level saves holds a subobject the package does not save, or holds none where the owner's archetype holds one
 *       (DecideSubObject);
 *     - a recorded single object field that is not a subobject field holds a subobject (a dynamically instanced class whose class default
 *       holds none there);
 *     - one array holds two subobjects of one name under different outers (an element's path holds only its name);
 *     - the walk meets a cycle (see Edge cases).
 *
 * Parameters:
 *   - InOwner, InSubObjectPropertyPath: the component (InSubObjectPropertyPath None), or one of its subobjects, at InSubObjectPropertyPath.
 *   - bInLevelSavesWholeOwner: this level saves every value of InOwner, as the call holding InOwner decided (the field pointing to InOwner,
 *     or to one of its outers, is saved by this level). False at the component, which no field points to: its own override set says whether
 *     its save is whole.
 *   - InSaveContext: the level's save, which says which objects the save writes (RecordLoadingRules::IsSaved). Null when InOwner
 *     belongs to a CDO (see GetCapturedAssetPath), which no package saves.
 *   - InOutHeaderOperations: gets the Add of each entry the level writes; null where the level holds no operation (a component saved
 *     whole, which is Replace, or the walk under the archetype's subobject captured as a replacement, FromArchetype).
 *   - OutSubObjects: gets the subobject captured at each subobject property path.
 *   - InOutWalking: the component and subobjects being walked, from the component down to the one holding InOwner (the recursion's own state;
 *     empty at the component).
 *
 * Steps, for each subobject a recorded field holds:
 *   - DecideSubObject mirrors the loading rules;
 *   - this function records its decision (the entry, the captured subobject, the header operation);
 *   - it walks under the subobject.
 *
 * Edge cases:
 *   - a subobject the save leaves out (RecordLoadingRules::IsSaved), in a field the level does not save, is captured as loading gives it:
 *     the archetype's subobject of the field (or its element of that name), which instancing gives the field. The level holds no operation
 *     under it; nothing is captured where the archetype has none.
 *   - in a field the level saves, the single field's subobject the save leaves out is not captured, and the level is not representable
 *     (DecideSubObject).
 *   - a recorded field leading back to a subobject being walked (InOwner itself, or the component or a subobject InOwner is under) would
 *     make the walk endless. That subobject is not walked again: its entry stays, with nothing captured under it, and the level is not
 *     representable (a record's nested values form a tree, which cannot hold the cycle loading gives). Example: a subobject Node whose field
 *     Next holds Node itself; the walk captures "Node" and "Node.Next", and stops there.
 *
 * Example: a mesh component Body whose material slot Tan holds a material wrapper. With InOwner = Body (InSubObjectPropertyPath None):
 *   - an entry "Tan" for the wrapper;
 *   - then its own subobjects' entries under "Tan".
 */
static bool CaptureSubObjects(const UClass& InComponentClass, const UObject& InOwner, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, bool bInLevelSavesWholeOwner, const FPackageStructuredMetadataContext* InSaveContext, FEntityMetaDataComponentHeader& InOutHeader, Record::Private::FHeaderOperations* InOutHeaderOperations, Record::FCapturedSubObjects& OutSubObjects, bool& bOutNotRepresentable, TArray<const UObject*>& InOutWalking)
{
	if (InOutWalking.Contains(&InOwner))
	{
		UE_LOGF(LogEntity, Warning, "Entity metadata: '%ls' of a %ls component holds '%ls', an object it is under: the level is not representable, its readers return Unavailable.", *InSubObjectPropertyPath.ToString(), *InComponentClass.GetName(), *InOwner.GetPathName());
		bOutNotRepresentable = true;
		return false;
	}
	InOutWalking.Push(&InOwner);
	const FOverriddenPropertySet* Overrides = FOverridableManager::Get().GetOverriddenProperties(&InOwner);
	const bool bOwnerSavedWhole = IsOverriddenWhole(Overrides);
	bool bHasValues = HasOwnValueOperations(InOwner, Overrides);
	// A recorded single object field of a dynamically instanced class is a subobject field only when it has an instanced flag or its class
	// default holds a subobject there (Generated::IsSubObjectField). With a null class default and no flag, a subobject the level puts there
	// (an object under the component, which the package saves with it) is what loading gives the field, but it has no place in the record:
	// the walk below skips the field, and a generated struct holds no hard reference. Not representable
	// @todo_sg_metadata classify such a field as Generated::IsSubObjectArrayField does (ShouldUseDynamicSubobjectInstancing), then check that
	// capture, decode and compose handle a null class default, with a parity case in Parity.NestedSubObjects.
	if (InOwner.GetClass()->ShouldUseDynamicSubobjectInstancing())
	{
		for (const FProperty* Property : Generated::GetRecordedProperties(InComponentClass, *InOwner.GetClass(), InSubObjectPropertyPath))
		{
			const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
			if (ObjectProperty != nullptr && CastField<FClassProperty>(Property) == nullptr && Property->ArrayDim == 1 && !Generated::IsSubObjectField(*InOwner.GetClass(), *Property) && IsElementSubObject(InOwner, ObjectProperty->GetObjectPropertyValue_InContainer(&InOwner)))
			{
				UE_LOGF(LogEntity, Verbose, "Entity metadata: '%ls' of '%ls' holds a subobject in a field the record does not take as a subobject field: the level is not representable.", *Property->GetName(), *InOwner.GetPathName());
				bOutNotRepresentable = true;
			}
		}
	}
	for (const FProperty* Property : Generated::GetSubObjectFieldsOf(InComponentClass, *InOwner.GetClass(), InSubObjectPropertyPath))
	{
		const FSubObjectField SubObjectField = MakeSubObjectField(InOwner, *Property, Overrides, bOwnerSavedWhole, bInLevelSavesWholeOwner);
		// An array tracked element by element (ExperimentalOverridableLogic) keeps per-element operations on load, which the element list
		// (saved whole on any operation, RecordLoadingRules::IsElementListSavedWhole) cannot say. No record rule records such an array today
		// (only C++ properties carry the flag); one that did reads not representable rather than with a wrong list
		// @todo_sg_metadata record such an array as a per-element delta (a name list delta, folded by compose), with a parity test. Not
		// reachable today: no record rule records an array of subobjects tracked element by element.
		if (SubObjectField.GetArrayProperty() != nullptr && SubObjectField.GetArrayProperty()->HasAnyPropertyFlags(CPF_ExperimentalOverridableLogic) && SubObjectField.FieldNode != nullptr && RecordLoadingRules::IsElementListSavedWhole(SubObjectField.FieldNode->GetOperation()))
		{
			UE_LOGF(LogEntity, Verbose, "Entity metadata: '%ls' of a %ls component is an array tracked element by element, which the record does not represent yet.", *Property->GetName(), *InComponentClass.GetName());
			bOutNotRepresentable = true;
		}
		bHasValues = bHasValues || SubObjectField.IsSavedByLevel();
		for (const UObject* FieldObject : GetFieldObjects(SubObjectField))
		{
			const FSubObjectDecision Decision = DecideSubObject(SubObjectField, FieldObject, InSaveContext);
			if (Decision.bNotRepresentable)
			{
				bOutNotRepresentable = true;
			}
			if (Decision.Capture == ESubObjectCapture::Skip)
			{
				continue;
			}
			const FEntityMetaDataRecordPathSegment Segment(Property->GetFName(), SubObjectField.GetArrayProperty() != nullptr ? Decision.Object->GetFName() : NAME_None);
			// The generated struct names an element's field after its whole segment ("Details[D0]"): a segment too long for a name, or one whose
			// text would read back as another path, has no field. The level is not representable
			// @todo_sg_metadata name an element's generated field by something shorter than its segment (its index in the element list), so that
			// an element of any name has a field. Not reachable today: element names are object names the editor makes (<class>_<n>), far
			// shorter than the limit, and object and property names never hold a path character
			if (!Segment.IsValid() || !Segment.FitsInName())
			{
				UE_LOGF(LogEntity, Warning, "Entity metadata: the subobject path segment '%ls' of a %ls component cannot name a record field (too long, or holding a path character): the level is not representable, its readers return Unavailable.", *Decision.Object->GetName().Left(200), *InComponentClass.GetName());
				bOutNotRepresentable = true;
				continue;
			}
			const FEntityMetaDataRecordPath Path = InSubObjectPropertyPath.Join(Segment);
			// Two elements of one name under different outers (one directly under the component, the other inside the array's owner): an
			// element's path holds only its name, so the record would hold one subobject where loading has two. The level is not representable
			if (const Record::FCapturedSubObject* Captured = OutSubObjects.Find(Path); SubObjectField.GetArrayProperty() != nullptr && Captured != nullptr && Captured->Object != Decision.Object)
			{
				UE_LOGF(LogEntity, Warning, "Entity metadata: '%ls' of a %ls component lists two subobjects named '%ls': the level is not representable, its readers return Unavailable.", *Path.ToString(), *InComponentClass.GetName(), *Decision.Object->GetName());
				bOutNotRepresentable = true;
				continue;
			}
			if (Decision.Capture == ESubObjectCapture::FromArchetype)
			{
				AddCapturedEntry(Path, *Decision.Object, InOutHeader);
				OutSubObjects.Add(Path, { Decision.Object, /*bInherited*/ true });
				// The level holds no operation under the archetype replacement: it does not save the field
				CaptureSubObjects(InComponentClass, *Decision.Object, Path, /*bInLevelSavesWholeOwner*/ false, InSaveContext, InOutHeader, /*InOutHeaderOperations*/ nullptr, OutSubObjects, bOutNotRepresentable, InOutWalking);
				// In a delta header, the entries under the replacement are not the level's own (no Add is written for them), so their
				// bValuesOnly must be false, as the decode reads it (ReadOwnOperations). The walk above has no header operations, so it does
				// not clear them itself. A header saved whole (InOutHeaderOperations null) keeps them: there every entry is the level's own
				if (InOutHeaderOperations != nullptr)
				{
					for (TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : InOutHeader.SubObjects)
					{
						if (Pair.Key.IsUnder(Path))
						{
							Pair.Value.bValuesOnly = false;
						}
					}
				}
				continue;
			}
			// An inherited subobject (not this level's own) its package saves without an override set: as for a component without one
			// (CaptureComponentLevelImpl), the save writes only what differs from the archetype, which the record does not represent yet.
			// A subobject this level saves whole starts from its class defaults, all its values this level's
			// @todo_sg_metadata record it as the save writes it (a property is this level's only when it differs from the archetype's).
			if (InSaveContext != nullptr && !Decision.bLevelSavesWholeSubObject && FOverridableManager::Get().GetOverriddenProperties(Decision.Object) == nullptr)
			{
				UE_LOGF(LogEntity, Verbose, "Entity metadata: subobject '%ls' of a %ls component has no override set: the level is not representable.", *Path.ToString(), *InComponentClass.GetName());
				bOutNotRepresentable = true;
			}
			OutSubObjects.Add(Path, { Decision.Object, /*bInherited*/ false });
			FEntityMetaDataSavedComponentSubObjectEntry& Entry = AddCapturedEntry(Path, *Decision.Object, InOutHeader);
			// The level holds every value under a subobject set at this level; neither such a subobject nor one saved whole saves a
			// reference instancing gives
			// Provisional: whether the level writes this entry is known only after the walk under the subobject; if it writes nothing, the flag
			// is cleared below
			Entry.bValuesOnly = Decision.bValuesOnly;
			const bool bObjectValues = CaptureSubObjects(InComponentClass, *Decision.Object, Path, Decision.bLevelSavesWholeSubObject, InSaveContext, InOutHeader, InOutHeaderOperations, OutSubObjects, bOutNotRepresentable, InOutWalking);
			bHasValues = bHasValues || bObjectValues;
			if (InOutHeaderOperations != nullptr && (SubObjectField.IsSavedByLevel() || Decision.bLevelSavesWholeSubObject || bObjectValues))
			{
				// Add, even for values only (bValuesOnly: the entry names the subobject they were saved for, see
				// FEntityMetaDataSavedComponentHeader::SubObjects):
				//   - a Modified map entry would be dropped on read where the path no longer exists (a renamed field);
				//   - loading still reads the values into the renamed field's subobject if it is the one saved for.
				// An element's path names its subobject: listing it or holding values for it is all an Add says
				InOutHeaderOperations->AddSubObject(Path);
			}
			else if (InOutHeaderOperations != nullptr)
			{
				// A delta header (InOutHeaderOperations set) where this level saves nothing for this subobject: no Add is written for its entry.
				// The entry is still in the header, because the header lists every subobject.
				// So bValuesOnly must be false here: the flag is only true on an entry the level writes.
				//   Example: Truck_1 leaves Tan and its wrapper untouched; "Tan" is listed, with no Add and bValuesOnly false.
				// Why not keep it true: the decode reads bValuesOnly as false on every entry the level does not write (ReadOwnOperations), and
				// the captured header must match what the decode reads back.
				// The entry is looked up again by Path: the walk under the subobject added entries to the map, so Entry may no longer be valid.
				InOutHeader.SubObjects[Path].bValuesOnly = false;
			}
		}
	}
	InOutWalking.Pop();
	return bHasValues;
}

/**
 * Fills InGeneratedStruct's fields at OutGeneratedValue from InSourceObject (same names), at every depth.
 *
 * Results:
 *   - the values, at OutGeneratedValue;
 *   - the operations of InSourceObject's override set (and its subobjects'), mirrored onto the node InGetNode makes in OutGeneratedOverrides;
 *   - a component or subobject saved whole (a Replace root, or no override set: see IsOverriddenWhole) is Replace;
 *   - null OutGeneratedOverrides: values only.
 *
 * Parameters:
 *   - InSubObjectPropertyPath: InSourceObject's subobject property path (empty for the component);
 *   - InSubObjects: its subobjects, those CaptureSubObjects captured, with no operations for one the level holds nothing of;
 *   - bInSavedObject: see GetCapturedAssetPath.
 */
static void CaptureValue(const UObject& InSourceObject, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const Record::FCapturedSubObjects& InSubObjects, const UScriptStruct& InGeneratedStruct, Record::FNodeGetter InGetNode, bool bInSavedObject, void* OutGeneratedValue, FOverriddenPropertySet* OutGeneratedOverrides)
{
	const UClass& SourceClass = *InSourceObject.GetClass();
	const FOverriddenPropertySet* SourceOverrides = FOverridableManager::Get().GetOverriddenProperties(&InSourceObject);
	const bool bWhole = IsOverriddenWhole(SourceOverrides);
	if (OutGeneratedOverrides != nullptr && bWhole)
	{
		FOverriddenPropertyNode& Node = InGetNode();
		Node.GetSubPropertyNodes().Reset();
		Node.SetOperation(EOverriddenPropertyOperation::Replace);
	}
	FOverriddenPropertySet* GeneratedFieldOverrides = bWhole ? nullptr : OutGeneratedOverrides;

	for (TFieldIterator<FProperty> It(&InGeneratedStruct); It; ++It)
	{
		const FProperty& GeneratedField = **It;
		const FEntityMetaDataRecordPathSegment Segment(GeneratedField.GetFName());
		const FProperty* SourceProperty = FindFProperty<FProperty>(&SourceClass, Segment.Field);
		if (!ensureMsgf(SourceProperty != nullptr, TEXT("%s has no property %s of its generated struct %s."), *SourceClass.GetName(), *Segment.Field.ToString(), *InGeneratedStruct.GetName()))
		{
			continue;
		}
		const FOverriddenPropertyNode* SourceOverrideNode = SourceOverrides != nullptr && !bWhole ? SourceOverrides->GetRootOverriddenPropertyNode().FindNode(FOverriddenPropertyNodeID(SourceProperty)) : nullptr;
		void* Destination = GeneratedField.ContainerPtrToValuePtr<void>(OutGeneratedValue);
		const FStructProperty* StructField = CastField<FStructProperty>(&GeneratedField);

		// An element of an array of subobjects, by name, and a subobject field: the subobject's value
		if (Segment.IsElement() || (StructField != nullptr && Generated::IsSubObjectField(SourceClass, *SourceProperty)))
		{
			const FEntityMetaDataRecordPath ChildPath = InSubObjectPropertyPath.Join(Segment);
			const Record::FCapturedSubObject* Captured = InSubObjects.Find(ChildPath);
			if (Captured != nullptr && Captured->Object != nullptr && StructField != nullptr && StructField->Struct != nullptr)
			{
				const FOverriddenPropertyNodeID ChildID(&GeneratedField);
				CaptureValue(*Captured->Object, ChildPath, InSubObjects, *StructField->Struct, [&]() -> FOverriddenPropertyNode& { return FindOrAddChild(ChildID, InGetNode(), *OutGeneratedOverrides); }, bInSavedObject, Destination, Captured->bInherited ? nullptr : GeneratedFieldOverrides);
			}
			continue;
		}

		// The element list of an array of subobjects: saved whole when the engine recorded an operation on the array
		if (Generated::IsSubObjectArrayField(SourceClass, *SourceProperty))
		{
			TArray<FName>& Names = *static_cast<TArray<FName>*>(Destination);
			Names.Reset();
			for (const UObject* ElementObject : GetArrayElements(InSourceObject, *CastFieldChecked<FArrayProperty>(SourceProperty)))
			{
				// An element the save does not write is null in the list, unless the archetype's element of that name replaces it
				const bool bCaptured = !IsElementSubObject(InSourceObject, ElementObject) || InSubObjects.Contains(InSubObjectPropertyPath.Join(SourceProperty->GetFName(), ElementObject->GetFName()));
				Names.Add(bCaptured ? GetElementListName(InSourceObject, ElementObject) : NAME_None);
			}
			if (GeneratedFieldOverrides != nullptr && (IsAlwaysOverridden(*SourceProperty) || (SourceOverrideNode != nullptr && RecordLoadingRules::IsElementListSavedWhole(SourceOverrideNode->GetOperation()))))
			{
				Record::Private::SetReplaced(FOverriddenPropertyNodeID(&GeneratedField), *OutGeneratedOverrides, InGetNode());
			}
			continue;
		}

		CopyFieldValue(InSourceObject, *SourceProperty, GeneratedField, bInSavedObject, OutGeneratedValue);
		if (GeneratedFieldOverrides == nullptr)
		{
			continue;
		}
		// The save writes an always overridden property whole on every level, as a Replace would
		if (IsAlwaysOverridden(*SourceProperty))
		{
			Record::Private::SetReplaced(FOverriddenPropertyNodeID(&GeneratedField), *OutGeneratedOverrides, InGetNode());
			continue;
		}
		if (!Record::Private::HasValueOperation(SourceOverrideNode))
		{
			continue;
		}
		FOverriddenPropertyNode& Node = InGetNode();
		if (GeneratedField.SameType(SourceProperty))
		{
			CopyFieldOperations(*SourceOverrideNode, GeneratedField, *OutGeneratedOverrides, Node);
		}
		else
		{
			Record::Private::SetReplaced(FOverriddenPropertyNodeID(&GeneratedField), *OutGeneratedOverrides, Node);
		}
	}
}

/**
 * Whether InProperty can matter to a later record rules change.
 *
 * Results, true when both:
 *   - editable (the only kind rules record, checked by the GeneratedRecordStructs validation);
 *   - read from a package by loading.
 *
 * Edge cases:
 *   - engine-maintained state saved on every level (cached bounds, global transform, back references) is left out: the rules never record it.
 */
static bool MayBeRecordedLater(const FProperty& InProperty)
{
	return InProperty.HasAnyPropertyFlags(CPF_Edit) && !InProperty.HasAnyPropertyFlags(CPF_Transient | CPF_SkipSerialization | CPF_Deprecated);
}

/** Whether any element of InProperty (every ArrayDim index of a C static array, the single value otherwise) differs between InObject and InArchetype. */
static bool DiffersFromArchetype(const FProperty& InProperty, const UObject& InObject, const UObject& InArchetype)
{
	for (int32 Index = 0; Index < InProperty.ArrayDim; ++Index)
	{
		if (!InProperty.Identical_InContainer(&InObject, &InArchetype, Index))
		{
			return true;
		}
	}
	return false;
}

/**
 * Adds to OutPropertyPathHashes the value property path hash (InSubObjectPropertyPathPrefix + name, HashPropertyPath) of every InObject
 * property its level saved a value for that InRecorded lacks.
 *
 * Parameters:
 *   - InSubObjectPropertyPathPrefix: InObject's subobject property path followed by '.', empty for the component.
 *
 * Why what the save writes decides, never the value alone:
 *   - an object saved as a delta (InOverrides set) saves every property with a value operation, whatever its value, and every always
 *     overridden property (IsAlwaysOverridden);
 *   - it saves every property when its override root is Replace (the root's operation then answers for each property);
 *   - an object with no override set saves the properties differing from its archetype;
 *   - for an object taken as saved whole (bInWhole: overridden whole, no override set (IsOverriddenWhole), or a subobject created at this
 *     level, whose archetype is its
 *     class default object; a component added at this level is not saved whole), a property differing from its archetype is listed too
 *     (any element of a C static array, DiffersFromArchetype).
 *
 * Edge cases:
 *   - subobject fields and arrays are left to the caller.
 *
 * Example: a subobject created at this level whose Scale was edited to 2.0 then back to its class default 1.0:
 *   - it keeps its operation, so the save writes Scale = 1.0 and Scale is listed;
 *   - why: loading keeps that 1.0 over a later class default change, so a rules change starting to record Scale must find the level stale.
 */
static void AddUnrecordedSavedValues(const UObject& InObject, const FString& InSubObjectPropertyPathPrefix, TConstArrayView<const FProperty*> InRecorded, const FOverriddenPropertySet* InOverrides, bool bInWhole, TArray<uint32>& OutPropertyPathHashes)
{
	const UObject* Archetype = InObject.GetArchetype();
	const FOverriddenPropertyNode* Root = InOverrides != nullptr ? &InOverrides->GetRootOverriddenPropertyNode() : nullptr;
	const bool bRootReplace = Root != nullptr && Root->GetOperation() == EOverriddenPropertyOperation::Replace;
	for (TFieldIterator<FProperty> It(InObject.GetClass()); It; ++It)
	{
		const FProperty* Property = *It;
		if (!MayBeRecordedLater(*Property) || InRecorded.Contains(Property) || Generated::IsSubObjectField(*InObject.GetClass(), *Property) || Generated::IsSubObjectArrayField(*InObject.GetClass(), *Property))
		{
			continue;
		}
		// An always overridden property is saved as Replace by overridable serialization, whatever its node holds (IsAlwaysOverridden)
		const bool bOperation = Root != nullptr && (IsAlwaysOverridden(*Property) || Record::Private::HasValueOperation(Root->FindNode(FOverriddenPropertyNodeID(Property))));
		const bool bSaved = bRootReplace || bOperation || (bInWhole && (Archetype == nullptr || DiffersFromArchetype(*Property, InObject, *Archetype)));
		if (bSaved)
		{
			OutPropertyPathHashes.AddUnique(Generated::HashPropertyPath(InSubObjectPropertyPathPrefix + Property->GetName()));
		}
	}
}

/**
 * AddUnrecordedSavedValues for InObject and, recursively, every subobject in its subobject fields and arrays, recorded or not.
 *
 * Why recorded or not: a field the rules start recording brings its subobjects' properties.
 *
 * Parameters:
 *   - InSubObjectPropertyPath: InObject's subobject property path, empty for the component;
 *   - InSubObjectPropertyPathPrefix: InSubObjectPropertyPath's text followed by '.', empty for the component: the start of every text this
 *     walk hashes (HashPropertyPath), kept as a string so a path of any length is hashed whole;
 *   - bInRecorded: InObject's properties are recorded (it is the component, or every field leading to it is recorded);
 *   - InOutWalking: the component and subobjects being walked, from the component down to InObject's owner (the recursion's own state;
 *     empty at the component).
 *
 * Edge cases:
 *   - a field leading back to a subobject being walked (InObject itself, or the component or a subobject InObject is under) would make the
 *     walk endless: that subobject is not walked again, so nothing is listed under that path (the field itself still is, when it is
 *     unrecorded and saved). Example: a subobject Node whose field Next holds Node itself; Node's values are listed under "Node." only.
 */
static void CollectUnrecordedSavedValues(const FPackageStructuredMetadataContext& InSaveContext, const UClass& InComponentClass, const UObject& InObject, const FEntityMetaDataRecordPath& InSubObjectPropertyPath, const FString& InSubObjectPropertyPathPrefix, bool bInRecorded, const FOverriddenPropertySet* InOverrides, bool bInWhole, TArray<uint32>& OutPropertyPathHashes, TArray<const UObject*>& InOutWalking)
{
	if (InOutWalking.Contains(&InObject))
	{
		UE_LOGF(LogEntity, Warning, "Entity metadata: '%ls' of a %ls component holds '%ls', an object it is under: its saved values are listed once, not under that path.", *InSubObjectPropertyPath.ToString(), *InComponentClass.GetName(), *InObject.GetPathName());
		return;
	}
	InOutWalking.Push(&InObject);
	const UClass& Class = *InObject.GetClass();
	// The path decides whether InObject is the component: the empty path is the component's. A recorded subobject's path is one the capture
	// made too (CaptureSubObjects)
	const TArray<const FProperty*> Recorded = !bInRecorded ? TArray<const FProperty*>() : Generated::GetRecordedProperties(InComponentClass, Class, InSubObjectPropertyPath);
	AddUnrecordedSavedValues(InObject, InSubObjectPropertyPathPrefix, Recorded, InOverrides, bInWhole, OutPropertyPathHashes);

	// The subobjects, recorded or not: AddUnrecordedSavedValues left out the subobject fields and arrays. For each one the rules may record
	// later:
	//   - the field itself is listed when the record does not record it but this level put another subobject in it (or saved the array);
	//   - then every subobject it holds that the save writes (RecordLoadingRules::IsSaved) is walked in turn, under its subobject property path;
	//   - a subobject under a field the rules do not record has none of its values recorded (bFieldRecorded false), so every value its level
	//     saved is listed.
	for (TFieldIterator<FProperty> It(&Class); It; ++It)
	{
		const FProperty* Field = *It;
		const bool bArray = Generated::IsSubObjectArrayField(Class, *Field);
		if (!MayBeRecordedLater(*Field) || (!bArray && !Generated::IsSubObjectField(Class, *Field)))
		{
			continue;
		}
		const bool bFieldRecorded = Recorded.Contains(Field);
		const FOverriddenPropertyNode* FieldNode = bInWhole ? nullptr : InOverrides->GetRootOverriddenPropertyNode().FindNode(FOverriddenPropertyNodeID(Field));
		if (!bFieldRecorded && (bInWhole || IsAlwaysOverridden(*Field) || Record::Private::HasValueOperation(FieldNode)))
		{
			// The level put another subobject in a field, or saved an array, the record does not record
			OutPropertyPathHashes.AddUnique(Generated::HashPropertyPath(InSubObjectPropertyPathPrefix + Field->GetName()));
		}
		// Each child with its segment: "Field[Element]" for an element, "Field" for a single field. The segment's text is appended to the
		// hashed prefix as the record path prints it, with no name made of it
		TArray<TPair<const UObject*, FEntityMetaDataRecordPathSegment>> Children;
		if (bArray)
		{
			for (const UObject* Element : GetArrayElements(InObject, *CastFieldChecked<FArrayProperty>(Field)))
			{
				if (IsElementSubObject(InObject, Element))
				{
					Children.Emplace(Element, FEntityMetaDataRecordPathSegment(Field->GetFName(), Element->GetFName()));
				}
			}
		}
		else if (const UObject* SubObject = CastFieldChecked<FObjectProperty>(Field)->GetObjectPropertyValue_InContainer(&InObject))
		{
			Children.Emplace(SubObject, FEntityMetaDataRecordPathSegment(Field->GetFName()));
		}
		for (const TPair<const UObject*, FEntityMetaDataRecordPathSegment>& Child : Children)
		{
			// The save writes no value of a subobject it leaves out (RecordLoadingRules::IsSaved)
			if (!RecordLoadingRules::IsSaved(InSaveContext, *Child.Key))
			{
				continue;
			}
			const FOverriddenPropertySet* ChildOverrides = FOverridableManager::Get().GetOverriddenProperties(Child.Key);
			const bool bChildWhole = bInWhole || IsOverriddenWhole(ChildOverrides) || Child.Key->GetArchetype() == Child.Key->GetClass()->GetDefaultObject();
			TStringBuilder<256> ChildPrefix;
			ChildPrefix << InSubObjectPropertyPathPrefix;
			Child.Value.AppendString(ChildPrefix);
			ChildPrefix << TEXT('.');
			CollectUnrecordedSavedValues(InSaveContext, InComponentClass, *Child.Key, InSubObjectPropertyPath.Join(Child.Value), FString(ChildPrefix.ToView()), bFieldRecorded, ChildOverrides, bChildWhole, OutPropertyPathHashes, InOutWalking);
		}
	}
	InOutWalking.Pop();
}

/**
 * The values InComponent's level saved that the record lacks (FEntityMetaDataSavedComponentHeader::UnrecordedSavedValues), on the
 * component and its subobjects at every depth (CollectUnrecordedSavedValues).
 *
 * Results:
 *   - the sorted value property path hashes;
 *   - for a class without record rules: the single GetNoRecordRulesMarker if the level saved any such value, else nothing.
 *
 * Why the marker: a class without record rules records nothing, so every edit would be listed, while a later change only needs to know the
 * level saved something the record lacks.
 */
static TArray<uint32> CollectUnrecordedSavedValues(const FPackageStructuredMetadataContext& InSaveContext, const verse::component& InComponent, const FOverriddenPropertySet* InObjectOverrides, bool bInWhole)
{
	TArray<uint32> Hashes;
	const UClass& Class = *InComponent.GetClass();
	const bool bHasRules = Rules::FindComponentRecordRulesClass(Class) != nullptr;
	TArray<const UObject*> Walking;
	CollectUnrecordedSavedValues(InSaveContext, Class, InComponent, FEntityMetaDataRecordPath(), FString(), /*bRecorded*/ true, InObjectOverrides, bInWhole, Hashes, Walking);
	if (!bHasRules && !Hashes.IsEmpty())
	{
		return { Generated::GetNoRecordRulesMarker() };
	}
	Hashes.Sort();
	return Hashes;
}

bool Record::Private::CaptureComponentLevelImpl(const verse::component& InComponent, const FPackageStructuredMetadataContext* InSaveContext, FComponentLevel& OutComponentLevel)
{
	const bool bSavedObject = InSaveContext != nullptr;
	OutComponentLevel = FComponentLevel();
	const UClass& Class = *InComponent.GetClass();
	FEntityMetaDataComponentHeader& Header = OutComponentLevel.Header.Emplace();

	const FOverriddenPropertySet* ObjectOverrides = FOverridableManager::Get().GetOverriddenProperties(&InComponent);
	const bool bWhole = IsOverriddenWhole(ObjectOverrides);
	// A component its package saves without an override set (pasted from text without override operations): the save writes only the
	// properties that differ from the archetype's, while the capture would record every recorded value as this level's own, so a value
	// equal to the archetype's at save time would stay in the record when the archetype changes it later. The level is not representable.
	// @todo_sg_metadata record such a component as the save writes it: a property is this level's only when it is not Identical to the
	// archetype's (every ArrayDim element, the save's port flags), as IsObjectArraySavedWhole does for an entity's arrays.
	if (bSavedObject && ObjectOverrides == nullptr)
	{
		UE_LOGF(LogEntity, Verbose, "Entity metadata: component '%ls' has no override set: its save writes only what differs from its archetype, which the record does not represent yet.", *InComponent.GetPathName());
		OutComponentLevel.bNotRepresentable = true;
	}
	FOverriddenPropertyNode& HeaderRoot = OutComponentLevel.HeaderOverrides.GetRootOverriddenPropertyNode();
	FOverriddenPropertyNode& PayloadRoot = OutComponentLevel.PayloadOverrides.GetRootOverriddenPropertyNode();
	FCapturedSubObjects SubObjects;
	TArray<const UObject*> Walking;
	FHeaderOperations HeaderOperations(OutComponentLevel.HeaderOverrides);
	// The header: every subobject this level holds, with its class and name (the payload struct depends on them). The result (values in or
	// under the component) is not needed: the header has no entry for the component itself, the entity record's components map lists it
	CaptureSubObjects(Class, InComponent, FEntityMetaDataRecordPath(), /*bInLevelSavesWholeOwner*/ false, InSaveContext, Header, bWhole ? nullptr : &HeaderOperations, SubObjects, OutComponentLevel.bNotRepresentable, Walking);

	const UScriptStruct* PayloadStruct = Generated::GetPayloadStruct(Class, Header);
	if (PayloadStruct == nullptr)
	{
		return false;
	}
	OutComponentLevel.Payload.InitializeAs(PayloadStruct);
	if (bWhole)
	{
		HeaderRoot.SetOperation(EOverriddenPropertyOperation::Replace);
		PayloadRoot.SetOperation(EOverriddenPropertyOperation::Replace);
	}

	// What this level saved beyond the record, so a later record rules change is noticed instead of read wrong. Not for CDOs, never
	// loaded from a package.
	if (InSaveContext != nullptr)
	{
		TArray<uint32> Unrecorded = CollectUnrecordedSavedValues(*InSaveContext, InComponent, ObjectOverrides, bWhole);
		if (!Unrecorded.IsEmpty())
		{
			Header.UnrecordedSavedValues = MoveTemp(Unrecorded);
			if (!bWhole)
			{
				HeaderOperations.ReplaceField(Generated::GetUnrecordedSavedValuesFieldName());
			}
		}
	}

	// The payload: the values of every recorded property of the component and of its subobjects, with this level's override operations
	CaptureValue(InComponent, FEntityMetaDataRecordPath(), SubObjects, *PayloadStruct, [&PayloadRoot]() -> FOverriddenPropertyNode& { return PayloadRoot; }, bSavedObject, OutComponentLevel.Payload.GetMutableMemory(), bWhole ? nullptr : &OutComponentLevel.PayloadOverrides);
	if (bWhole)
	{
		PayloadRoot.GetSubPropertyNodes().Reset();
		PayloadRoot.SetOperation(EOverriddenPropertyOperation::Replace);
	}
	checkSlow(Header.HasClassOfEveryEntry());
	return true;
}

bool Write::CaptureComponentLevel(const FPackageStructuredMetadataContext& InSaveContext, const verse::component& InComponent, Record::FComponentLevel& OutComponentLevel)
{
	return Record::Private::CaptureComponentLevelImpl(InComponent, &InSaveContext, OutComponentLevel);
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
