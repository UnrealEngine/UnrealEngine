// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * Compose, record half: one level's record folded over the parent level's composed record, component by component (header, then payload).
 */

#include "MetaData/Compose/EntityMetaDataComposeEntityRecordLevel.h"
#include "MetaData/Record/EntityMetaDataRecord.h"

#if WITH_EDITORONLY_DATA

#include "Entity.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsPrivate.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/OverridableManager.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UnrealType.h"
#include "Assets/AssetTypes.h"
#include "MetaData/Record/EntityMetaDataComponentLevelPrivate.h"
#include "MetaData/Compose/EntityMetaDataComposeLevelReport.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRulesInternal.h"
#include "MetaData/Record/EntityMetaDataComponentLevel.h"
#include "MetaData/Record/EntityMetaDataComponentLevelCodec.h"
#include "MetaData/Record/EntityMetaDataRecordFormat.h"
#include "MetaData/Record/EntityMetaDataRecordFormatInternal.h"
#include "MetaData/Record/EntityMetaDataRecordPath.h"

namespace UE::EntityMetaData
{

/**
 * Whether InComponentLevel's whole payload is set at this level: its payload root is Replace (a component created or overridden whole here). False
 * for a level without a payload.
 */
static bool IsPayloadSetWhole(const Record::FComponentLevel& InComponentLevel)
{
	return InComponentLevel.Payload.GetScriptStruct() != nullptr && InComponentLevel.PayloadOverrides.GetRootOverriddenPropertyNode().GetOperation() == EOverriddenPropertyOperation::Replace;
}

/**
 * Whether the value at InValuePropertyPath is under a subobject that starts from its class's defaults at InComponentLevel
 * (FComponentLevel::NewSubObjects): nothing a parent level lacked reaches it.
 *
 * Example: Truck_1 put a new wrapper RedWrapper_0 in Tan ("Tan" is a new subobject): "Tan.Color" is under it, "Tan" itself is not.
 */
static bool IsInNewSubObject(const Record::FComponentLevel& InComponentLevel, const FEntityMetaDataRecordPath& InValuePropertyPath)
{
	for (const FEntityMetaDataRecordPath& NewSubObject : InComponentLevel.NewSubObjects)
	{
		if (InValuePropertyPath.IsUnder(NewSubObject))
		{
			return true;
		}
	}
	return false;
}

static bool AreAllFieldsSetAtLevel(const UStruct& InStruct, const FOverriddenPropertyNode& InNode);

/**
 * Whether the value of InProperty, whose override node at a level is InNode (null: none), is set at that level whole: loading reads none of
 * it from the parent level.
 *
 * Results:
 *   - false without a node;
 *   - true with Replace or Add;
 *   - a struct with nodes for its fields (set field by field): true only when every field of it is set (AreAllFieldsSetAtLevel);
 *   - else false: a container changed element by element (Modified, with Add or Remove operations on its elements) still holds the parent
 *     level's other elements, as loading applies the saved changes onto the inherited container (FMapProperty and FArrayProperty read the
 *     removed and added elements onto the value they already hold).
 *
 * Example: Truck_1 sets only the Translation of its transform's LocalTransform: LocalTransform is not set whole (its Rotation and Scale still
 * come from the parent level), its Translation is.
 */
static bool IsFieldValueSetAtLevel(const FProperty& InProperty, const FOverriddenPropertyNode* InNode)
{
	if (InNode == nullptr)
	{
		return false;
	}
	const EOverriddenPropertyOperation Operation = InNode->GetOperation();
	if (Operation == EOverriddenPropertyOperation::Replace || Operation == EOverriddenPropertyOperation::Add)
	{
		return true;
	}
	// A struct set field by field: tagged loading reads the fields the level did not save from the parent level
	const FStructProperty* StructProperty = CastField<FStructProperty>(&InProperty);
	if (StructProperty != nullptr && StructProperty->Struct != nullptr && !InNode->GetSubPropertyNodes().IsEmpty())
	{
		return AreAllFieldsSetAtLevel(*StructProperty->Struct, *InNode);
	}
	// A container changed element by element: its other elements are the parent level's
	return false;
}

/** Whether every field of InStruct, a struct whose override node at a level is InNode, is set at that level whole (IsFieldValueSetAtLevel). */
static bool AreAllFieldsSetAtLevel(const UStruct& InStruct, const FOverriddenPropertyNode& InNode)
{
	for (TFieldIterator<FProperty> It(&InStruct); It; ++It)
	{
		if (!IsFieldValueSetAtLevel(**It, InNode.FindNode(FOverriddenPropertyNodeID(*It))))
		{
			return false;
		}
	}
	return true;
}

/**
 * Whether InComponentLevel sets the value at InValuePropertyPath itself, as a level read from its own bytes (DecodeComponentLevel) holds it.
 *
 * Results:
 *   - true when a field on the way has Replace or Add (the value itself, or a struct above it, set whole at this level);
 *   - for the value itself, IsFieldValueSetAtLevel: true when its node is Replace or Add, or for a struct set field by field when every field
 *     of it is; never for a container changed element by element (its other elements are the parent level's);
 *   - false when the walk finds no node, or no operation, for the path.
 *
 * Example: Truck_1 sets the MyScalarParam of Body's material wrapper Tan: "Tan.MyScalarParam" is set at Truck_1's level, "Tan.Color" is not.
 */
static bool IsValueSetAtLevel(const Record::FComponentLevel& InComponentLevel, const FEntityMetaDataRecordPath& InValuePropertyPath)
{
	const FOverriddenPropertyNode* Node = &InComponentLevel.PayloadOverrides.GetRootOverriddenPropertyNode();
	const UStruct* Struct = InComponentLevel.Payload.GetScriptStruct();
	for (int32 Index = 0; Index < InValuePropertyPath.Num(); ++Index)
	{
		// A segment naming no field leaves the stale path (the safe side)
		const FProperty* Property = Struct != nullptr ? InValuePropertyPath[Index].FindFieldIn(*Struct) : nullptr;
		Node = Property != nullptr ? Node->FindNode(FOverriddenPropertyNodeID(Property)) : nullptr;
		// No node: nothing on the way is set at this level
		if (Node == nullptr)
		{
			return false;
		}
		// The field set whole at this level: everything under it is this level's
		const EOverriddenPropertyOperation Operation = Node->GetOperation();
		if (Operation == EOverriddenPropertyOperation::Replace || Operation == EOverriddenPropertyOperation::Add)
		{
			return true;
		}
		// The value itself: a struct set field by field is set only when every field is; a container changed element by element is not
		if (Index == InValuePropertyPath.Num() - 1)
		{
			return IsFieldValueSetAtLevel(*Property, Node);
		}
		// A struct on the way, not set whole: go down into it
		const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
		Struct = StructProperty != nullptr ? StructProperty->Struct.Get() : nullptr;
	}
	return false;
}

/**
 * Removes from InOutStaleFields the stale fields InComponentLevel sets itself, as a level read from its own bytes (DecodeComponentLevel) holds them:
 * what remains is what the parent levels lacked and this level still inherits.
 *
 * For: the component's stale fields (FEntityMetaDataComposedComponent::StaleFields), which the readers use. A stale field it removes reads
 * Valid, so it removes a path only when this level gives the whole value: when unsure, the path stays.
 *
 * A stale field is set at this level when:
 *   - the whole payload is set at this level (IsPayloadSetWhole);
 *   - it is under a subobject that starts from its class's defaults at this level (IsInNewSubObject). These come from ConvertPayload during
 *     the decode, which starts such subobjects from their class defaults (FComponentLevel::NewSubObjects);
 *   - the value itself is set whole (Replace or Add), or a struct above it is (IsValueSetAtLevel). A struct set field by field counts only
 *     when every field of it is set, and a container changed element by element never counts: loading reads the rest from the parent level,
 *     whose values are the stale ones.
 *
 * Not merged with CollectPropertyPathsSetAtLevel, which lists what a level wrote for the levels report and the metadata viewer. Where the
 * two differ on purpose:
 *   - a new subobject under a field with no override node: the stale paths under it are removed (IsInNewSubObject), the list has nothing;
 *   - a struct set field by field: the stale path of the struct stays until every field is set, the list names the fields set;
 *   - a stale path equal to a new subobject's own path ("Tan" itself, not "Tan.Color"): not removed by IsInNewSubObject, listed with Add.
 *     They differ only when the decode finds no archetype for the subobject;
 *   - a container changed element by element (an element added or removed): the stale path of the container stays, the list names it as
 *     Modified.
 *
 * Edge case: the empty path (the component itself) is never a stale field; it would get the checks, and its walk finds nothing.
 *
 * Examples:
 *   - P_Truck saved CastShadow before the record rules recorded it, so P_Truck's Body has StaleFields [CastShadow]. Truck_1 sets CastShadow
 *     itself: CastShadow is removed, the value is known again at Truck_1's level.
 *   - P_Truck's transform has StaleFields [LocalTransform]. Truck_1 sets only LocalTransform's Translation: LocalTransform stays, its
 *     Rotation and Scale are still P_Truck's unknown values.
 */
static void RemoveStaleFieldsSetAtLevel(const Record::FComponentLevel& InComponentLevel, TArray<FEntityMetaDataRecordPath>& InOutStaleFields)
{
	if (InOutStaleFields.IsEmpty() || InComponentLevel.Payload.GetScriptStruct() == nullptr)
	{
		return;
	}
	const bool bPayloadSetWhole = IsPayloadSetWhole(InComponentLevel);
	InOutStaleFields.RemoveAll([&InComponentLevel, bPayloadSetWhole](const FEntityMetaDataRecordPath& Path)
	{
		return bPayloadSetWhole || IsInNewSubObject(InComponentLevel, Path) || IsValueSetAtLevel(InComponentLevel, Path);
	});
}

/**
 * Adds to OutPaths the value property paths InComponentLevel sets among the fields of InStruct, a struct of InComponentLevel's payload at InPath (empty: the
 * payload itself), whose override node is InNode. Returns whether it added anything. A field named after an array element ("Details[D0]") adds the
 * segment {Details, D0}.
 *
 * Per field, the first case that applies:
 *   - a subobject that starts from its class's defaults at this level: listed with Add (everything in it is this level's);
 *   - no override node: nothing set under it;
 *   - Replace or Add: listed with that operation (set whole at this level);
 *   - a struct with fields set: its fields, not the struct;
 *   - a value operation of its own (a container changed element by element, or a struct with its own operation and no field set): listed
 *     with Modified.
 */
static bool CollectPropertyPathsSetUnder(const Record::FComponentLevel& InComponentLevel, const UStruct& InStruct, const FOverriddenPropertyNode& InNode, const FEntityMetaDataRecordPath& InPath, TArray<Compose::FPropertyPathSetAtLevel>& OutPaths)
{
	bool bListed = false;
	for (TFieldIterator<FProperty> It(&InStruct); It; ++It)
	{
		const FEntityMetaDataRecordPath Path = InPath.Join(It->GetFName());
		// A subobject that starts from its class's defaults at this level: everything in it is this level's
		if (InComponentLevel.NewSubObjects.Contains(Path))
		{
			OutPaths.Add(
			{
				.Path = Path,
				.Operation = EOverriddenPropertyOperation::Add,
			});
			bListed = true;
			continue;
		}
		// No node: nothing under the field is set at this level
		const FOverriddenPropertyNode* Sub = InNode.FindNode(FOverriddenPropertyNodeID(*It));
		if (Sub == nullptr)
		{
			continue;
		}
		// The field set whole at this level
		const EOverriddenPropertyOperation Operation = Sub->GetOperation();
		if (Operation == EOverriddenPropertyOperation::Replace || Operation == EOverriddenPropertyOperation::Add)
		{
			OutPaths.Add(
			{
				.Path = Path,
				.Operation = Operation,
			});
			bListed = true;
			continue;
		}
		// A struct: its fields; the struct itself when it has an operation of its own and none of its fields is set
		const FStructProperty* StructProperty = CastField<FStructProperty>(*It);
		if (StructProperty != nullptr && StructProperty->Struct != nullptr && CollectPropertyPathsSetUnder(InComponentLevel, *StructProperty->Struct, *Sub, Path, OutPaths))
		{
			bListed = true;
			continue;
		}
		// A value with an operation of its own: a container changed element by element
		if (Record::Private::HasValueOperation(Sub))
		{
			OutPaths.Add(
			{
				.Path = Path,
				.Operation = EOverriddenPropertyOperation::Modified,
			});
			bListed = true;
		}
	}
	return bListed;
}

/**
 * The value property paths InComponentLevel sets itself, as a level read from its own bytes (DecodeComponentLevel) holds them, for the levels report
 * and the metadata viewer: what the level wrote, field by field.
 *
 * Not merged with RemoveStaleFieldsSetAtLevel, which decides the stale fields the readers use; where the two differ on purpose, see there.
 *
 * Results:
 *   - OutPaths in payload field order, each with the operation that sets it (CollectPropertyPathsSetUnder);
 *   - a struct is entered (its fields listed, not the struct), except a struct with its own operation and no field set, listed itself;
 *   - when the whole payload is set at this level (IsPayloadSetWhole, which the report also gives on its own): every top-level field of the
 *     payload, with Replace.
 *
 * Example: Truck_1, an instance of prefab P_Truck with mesh component Body, sets Body's CastShadow and the MyScalarParam of Body's material
 * wrapper Tan. For Body:
 *
 * Output: [CastShadow (Replace), Tan.MyScalarParam (Replace)] (both set whole at Truck_1's level).
 */
static void CollectPropertyPathsSetAtLevel(const Record::FComponentLevel& InComponentLevel, TArray<Compose::FPropertyPathSetAtLevel>& OutPaths)
{
	OutPaths.Reset();
	const UScriptStruct* PayloadStruct = InComponentLevel.Payload.GetScriptStruct();
	if (PayloadStruct == nullptr)
	{
		return;
	}
	// The whole payload set at this level: every value of the component is this level's
	if (IsPayloadSetWhole(InComponentLevel))
	{
		for (TFieldIterator<FProperty> It(PayloadStruct); It; ++It)
		{
			OutPaths.Add(
			{
				.Path = FEntityMetaDataRecordPath(It->GetFName()),
				.Operation = EOverriddenPropertyOperation::Replace,
			});
		}
		return;
	}
	CollectPropertyPathsSetUnder(InComponentLevel, *PayloadStruct, InComponentLevel.PayloadOverrides.GetRootOverriddenPropertyNode(), FEntityMetaDataRecordPath(), OutPaths);
}

namespace
{

/** How a step of FComponentLevelComposer ends for its component. */
enum class EComponentStep : uint8
{
	/** The component goes on to the next step. */
	Continue,

	/** The component is done: left out (MarkLeftOut) or unknown (MarkUnknown). */
	Stop,
};

/**
 * This level's components map delta, decoded (FEntityRecordLevelComposer::ReadComponentOverrides), as loading applies it over the inherited
 * components.
 *
 * Example: Truck_1 changes Body's sort priority and deletes a component Siren:
 *   - SavedLevels holds Body -> Truck_1's bytes for Body;
 *   - Operations holds Body -> Modified and Siren -> Remove.
 */
struct FComponentOverrides
{
	/** Component name -> its saved level bytes (header and payload), decoded from FEntityMetaDataSavedRecord::ComponentsDelta. */
	FEntityMetaDataSavedComponentLevelMap SavedLevels;

	/** Component name -> Add, Modified or Remove, by the name the level's package saved the component under. */
	TMap<FName, EOverriddenPropertyOperation> Operations;
};

class FComponentLevelComposer;

/**
 * Composes one level's record over the inherited composed record (Compose::ComposeEntityRecordLevel), one step per method; holds what the
 * steps share, and what each component's FComponentLevelComposer reads and fills.
 *
 * Steps, in the order ComposeEntityRecordLevel calls them, each once:
 *   1. StartFromInherited: the inherited components, their order, what the parent levels could not compose.
 *   2. ReadComponentOverrides: this level's components map delta.
 *   3. ApplyRemovals: the components this level removes.
 *   4. ComposeOwnComponents: each component this level adds or changes, one FComponentLevelComposer each.
 *   5. KeepExportClassesOfInheritedComponents: on an instance, the classes its package saved the inherited subobjects with.
 *   6. Finish: one component per key type, and the composed record. Moves the state out.
 *
 * Example: Truck_1, an instance of prefab P_Truck, changes the sort priority of P_Truck's mesh component Body. Composing Truck_1's level:
 *   - StartFromInherited: Components holds P_Truck's Body;
 *   - ReadComponentOverrides: ComponentOverrides.Operations holds Body -> Modified;
 *   - ComposeOwnComponents: Body is read over P_Truck's Body;
 *   - Finish: Truck_1's composed record, its Body with Truck_1's sort priority.
 */
class FEntityRecordLevelComposer
{
public:
	UE_NONCOPYABLE(FEntityRecordLevelComposer);

	FEntityRecordLevelComposer(const FEntityMetaDataComposedRecord* InInherited, const FEntityMetaDataSavedRecord& InLevelRecord, bool bInPrefabLevel, Compose::FComposeLevelReport* OutReport);

	void StartFromInherited();
	void ReadComponentOverrides();
	void ApplyRemovals();
	void ComposeOwnComponents();
	void KeepExportClassesOfInheritedComponents();
	bool Finish(FEntityMetaDataComposedRecord& OutComposed);

private:
	// One component's steps read and fill the level's state
	friend class FComponentLevelComposer;

	void AddUncomposed(FName InComponentName, const FTopLevelAssetPath& InClassPath, bool bInPlaceholderClass = false);
	bool IsUncomposed(FName InComponentName) const;
	void RemoveUncomposed(FName InComponentName);
	void ClearValuesOfUncomposed();
	const FEntityMetaDataUncomposedComponent* FindInheritedUncomposed(FName InComponentName) const;
	void KeepComponentReport(FName InComponentName, Compose::FComposeLevelReport::FComponent& InOutComponentReport);

	/** The inherited level's composed record; null for a level that inherits nothing. */
	const FEntityMetaDataComposedRecord* Inherited;

	/** The level being composed. */
	const FEntityMetaDataSavedRecord& LevelRecord;

	/** The level is a prefab level (its default object is what derived levels are loaded over), not an instance. */
	const bool bPrefabLevel;

	/** What the caller asked to see of this level (the metadata viewer): the operations, then per component what was decided. Null when not asked. */
	Compose::FComposeLevelReport* LevelReport;

	// The classes of the objects this level's package saves (FEntityMetaDataRecordDecoded::ExportClasses). Unset (read as none) for a record
	// read from its bytes alone: compose then refuses the record if it lists components. NoExportClasses is declared first, so it is built
	// before the reference to it
	const FEntityMetaDataExportClasses NoExportClasses;
	const FEntityMetaDataExportClasses& ExportClasses;

	/** The level's name and asset path tables, which its bytes index. */
	const Record::FRecordTables OwnTables;

	// The components the inherited level's object holds, in components array order. An instance's initialization dropped a key type's
	// duplicates; a prefab level's default object, which this level is loaded over, keeps them (ShadowedComponents)
	TMap<FName, FEntityMetaDataComposedComponent> Components;
	TArray<FName> Order;
	TArray<FName, TInlineAllocator<8>> InheritedComponentNames;

	// What the parent levels named but could not compose stays unknown in the derived levels, unless a level removes or composes it
	TArray<FEntityMetaDataUncomposedComponent> Uncomposed;

	// This level's component list, or a parent level's, could not be read (FEntityMetaDataComposedRecord::bComponentListUnknown): carried down
	// from the inherited record, set by ReadComponentOverrides
	bool bComponentListUnknown = false;

	/** The record does not represent the entity at this level (FEntityMetaDataComposedRecord::Issues gets EIssue::NotRepresentable). */
	bool bNotRepresentable = false;

	/** Every component the level names was composed; false makes ComposeEntityRecordLevel return false. */
	bool bAllComposed = true;

	/** This level's components map delta, decoded (ReadComponentOverrides). */
	FComponentOverrides ComponentOverrides;

	/** The components this level removes, which the composed record keeps (FEntityMetaDataComposedRecord::RemovedComponents). */
	TArray<FName> RemovedNames;

	// The components read with the classes this level's package saved their inherited subobjects with
	// (RecordLoadingRules::GetInheritedSubObjectClasses)
	TSet<FName> ComponentsReadWithSavedClasses;

	// The components KeepExportClassesOfInheritedComponents made unknown, and only those: their values could not be given the classes this
	// level's package saved their subobjects with. ClearValuesOfUncomposed keeps their values: the component's own values are right, only
	// the subobjects whose class differs are not
	TSet<FName> ComponentsUnknownBySavedClasses;
};

/**
 * Composes one component this level adds or changes into the level's Components, or leaves it out or unknown; built on the stack by
 * FEntityRecordLevelComposer::ComposeOwnComponents, once per component, and used once (Compose). Its members are what each step found, for
 * the steps after it.
 *
 * Steps (Compose), each of which can end the component (left out: MarkLeftOut; unknown: MarkUnknown):
 *   1. ResolveComponentClass: the class loading creates it with.
 *   2. ResolveClassConflict: how it meets an inherited component of its name and of another class.
 *   3. IsOverUnknownInherited: read over an inherited component a parent level could not compose, it stays unknown.
 *   4. FindParentLevel: what its bytes are read over.
 *   5. ReadComponentValues: its values (DecodeOwnValues, through Record::DecodeComponentLevel and its FComponentLevelDecoder).
 *   6. MarkStaleFields: the values its level saved before the record rules recorded them.
 *   7. Place: its place in Components and in the components array.
 * Then its report, whatever the steps decided.
 *
 * Example: Truck_1 changes the sort priority of the mesh component Body it inherits from P_Truck. For Truck_1's Body:
 *   - SavedComponentName and ComponentName are Body, Operation is Modified;
 *   - Class is the mesh class (1), the class of P_Truck's Body (2), which P_Truck composed (3): InheritedComponent is P_Truck's composed Body;
 *   - ParentHeader and ParentPayload point at P_Truck's Body, which Truck_1's bytes are decoded over (4, 5);
 *   - ComposedComponent, P_Truck's Body values with Truck_1's sort priority, replaces P_Truck's Body in Components, at its place (7).
 */
class FComponentLevelComposer
{
public:
	UE_NONCOPYABLE(FComponentLevelComposer);

	FComponentLevelComposer(FEntityRecordLevelComposer& InEntityRecordLevelComposer, FName InSavedComponentName, EOverriddenPropertyOperation InOperation);

	void Compose();

private:
	void RunSteps();
	EComponentStep ResolveComponentClass();
	EComponentStep ResolveClassConflict();
	bool IsOverUnknownInherited() const;
	EComponentStep FindParentLevel();
	EComponentStep ReadComponentValues();
	EComponentStep DecodeOwnValues();
	void MarkStaleFields();
	void Place();
	EComponentStep MarkUnknown(const FTopLevelAssetPath& InClassPath, bool bInPlaceholderClass = false);
	EComponentStep MarkLeftOut();

	// Declared in the order the constructor initializes them: bSavedWithoutValues reads Entry, Entry reads Level and SavedComponentName

	/** The level this component belongs to: the shared state (Components, Order, Uncomposed, bAllComposed, bNotRepresentable, the report...). */
	FEntityRecordLevelComposer& Level;

	/**
	 * The name the level's package saved the component under: the components delta's key, the export's name, and the name the level's own
	 * bytes are read under (RecordLoadingRules::GetInheritedSubObjectClasses, Record::DecodeComponentLevel), even when compose renames the
	 * component.
	 */
	const FName SavedComponentName;

	/** Add or Modified, as the level's components delta says. */
	const EOverriddenPropertyOperation Operation;

	/**
	 * The component's name in the composed record, and the key of its report: SavedComponentName, unless ResolveClassConflict renames it out
	 * of the way (EComponentClassConflict::Rename).
	 *
	 * Example: Truck_1 added a component Horn, and P_Truck has since gained a Horn of another class: ComponentName is Horn_0,
	 * SavedComponentName stays Horn.
	 */
	FName ComponentName;

	/** The level's bytes for the component (FComponentOverrides::SavedLevels, which is not changed while the components are composed). */
	const FEntityMetaDataSavedComponentLevel& Entry;

	/** Saved without values (see BuildEntityRecord): no header bytes and no payload bytes, the component holds what it inherits. */
	const bool bSavedWithoutValues;

	/** The class of the export the level's package saves under SavedComponentName; null when the package has no export of that name. */
	FTopLevelAssetPath ExportClassPath;

	/** The class loading creates the component with, after redirects (or the inherited component's, ReadAsInheritedClass), and its path. */
	UClass* Class = nullptr;
	FTopLevelAssetPath ClassPath;

	/**
	 * The inherited component of ComponentName that this level is read over; null when there is none, or when this level's component
	 * replaces it (ReplaceInPlace, Rename). Points into the level's Components: valid until Place adds the component there.
	 */
	const FEntityMetaDataComposedComponent* InheritedComponent = nullptr;

	/** How this level's component meets the inherited component of its name (RecordLoadingRules::DecideComponentClassConflict). */
	RecordLoadingRules::EComponentClassConflict Conflict = RecordLoadingRules::EComponentClassConflict::None;

	/** ReadOverSubclass: the inherited component converted to this level's class, which the level's bytes are read over. */
	Record::FComponentLevel ConvertedParent;
	bool bConvertedParent = false;

	/** This level folds onto the inherited component of the same class and name, which loading makes its archetype (FindParentLevel). */
	bool bFoldsOntoInherited = false;

	/**
	 * What the level's bytes are read over (FindParentLevel): ConvertedParent, InheritedComponent, or the class's defaults level. Never null
	 * once FindParentLevel continued.
	 */
	const TOptional<FEntityMetaDataComponentHeader>* ParentHeader = nullptr;
	const FInstancedStruct* ParentPayload = nullptr;

	/** The component as composed at this level (ReadComponentValues). */
	FEntityMetaDataComposedComponent ComposedComponent;

	/** The level's own bytes were decoded into ComposedComponent (DecodeOwnValues). */
	bool bReadOwnValues = false;

	/** What was decided for the component (FComposeLevelReport::Components), kept under ComponentName whatever the steps decided. */
	Compose::FComposeLevelReport::FComponent ComponentReport;
};

FEntityRecordLevelComposer::FEntityRecordLevelComposer(const FEntityMetaDataComposedRecord* InInherited, const FEntityMetaDataSavedRecord& InLevelRecord, bool bInPrefabLevel, Compose::FComposeLevelReport* OutReport)
	: Inherited(InInherited)
	, LevelRecord(InLevelRecord)
	, bPrefabLevel(bInPrefabLevel)
	, LevelReport(OutReport)
	, ExportClasses(InLevelRecord.Decoded.ExportClasses.IsSet() ? InLevelRecord.Decoded.ExportClasses.GetValue() : NoExportClasses)
	, OwnTables(InLevelRecord.NameTable, InLevelRecord.AssetPathTable)
{
}

/**
 * Step 1: starts the level from what it inherits: the inherited components in components array order, every name they and the parent
 * levels' uncomposed entries hold, and whether the record represents the entity.
 *
 * Steps:
 *   1. NotRepresentable: this level's own (FEntityMetaDataSavedRecord::bNotRepresentable), or carried down from the inherited record.
 *   2. An object this level's package saves that a class redirect with value changes renames on load makes the level not representable.
 *   3. The inherited components, the shadowed ones included, and their order.
 *   4. The parent levels' uncomposed entries, and whether a parent level's component list could not be read (bComponentListUnknown).
 *   5. InheritedComponentNames: the inherited components' names, and the names of the parent levels' uncomposed entries.
 *
 * Example: P_Truck's composed record holds Body. Composing Truck_1: Components and Order hold Body, InheritedComponentNames holds Body.
 */
void FEntityRecordLevelComposer::StartFromInherited()
{
	// A level the record does not represent leaves the entity unrepresented in its derived levels too: only that bit of the inherited issues
	// carries down (FEntityMetaDataSavedRecord::bNotRepresentable, FEntityMetaDataComposedRecord::Issues)
	bNotRepresentable = LevelRecord.bNotRepresentable || (Inherited != nullptr && EnumHasAnyFlags(Inherited->Issues, EIssue::NotRepresentable));
	// Not supported yet: an object this level's package saves that a class redirect with value changes renames on load. The record names it
	// by its saved name, and following the rename is not implemented (RecordLoadingRules::IsExportRenamedOnLoad), so the level is not
	// representable. Checked only while the level is still representable, up to the first renamed object.
	// The export key is "Body" for a component and "Body.TanWrapper_0" for a subobject: its last name is the object's own name, which a class
	// redirect's value changes list (mesh_component_0 -> emr_body)
	if (!bNotRepresentable)
	{
		for (const TPair<FString, FSoftClassPath>& ExportKeyAndClass : ExportClasses.ClassesByExportKey)
		{
			int32 Dot = INDEX_NONE;
			const FName ObjectName(ExportKeyAndClass.Key.FindLastChar(TEXT('.'), Dot) ? ExportKeyAndClass.Key.RightChop(Dot + 1) : ExportKeyAndClass.Key);
			if (RecordLoadingRules::IsExportRenamedOnLoad(ExportKeyAndClass.Value.GetAssetPath(), ObjectName))
			{
				UE_LOGF(LogEntity, Verbose, "Entity metadata: a class redirect with value changes renames '%ls' (%ls) of a '%ls' record on load; the record does not represent it.", *ExportKeyAndClass.Key, *ExportKeyAndClass.Value.ToString(), *LevelRecord.ClassPath.ToString());
				bNotRepresentable = true;
				break;
			}
		}
	}
	if (Inherited == nullptr)
	{
		return;
	}
	// The inherited uncomposed entries carry down to this level. Why: the component exists on load, so its readers answer Stale or
	// Unavailable instead of NotPresent. An entry is cleared when this level removes the component (ApplyRemovals) or reads it
	// (FComponentLevelComposer::Place). An unknown component list carries down the same way, and no level clears it
	Uncomposed = Inherited->UncomposedComponents;
	bComponentListUnknown = Inherited->bComponentListUnknown;
	// Append cannot overwrite a component: a name is in Components or in ShadowedComponents, never both. ComponentOrder keeps the names of
	// both, and the dedup runs again at the end of this level with the same rule (Finish)
	Components = Inherited->Components;
	Components.Append(Inherited->ShadowedComponents);
	Order = Inherited->ComponentOrder;
	Order.RemoveAll([this](FName Name) { return !Components.Contains(Name); });
	for (const TPair<FName, FEntityMetaDataComposedComponent>& Pair : Components)
	{
		Order.AddUnique(Pair.Key);
	}
	Components.GetKeys(InheritedComponentNames);
	// A component a parent level named but could not compose is inherited too: this level's removal of or operations on it read as for
	// a composed one
	for (const FEntityMetaDataUncomposedComponent& Entry : Uncomposed)
	{
		InheritedComponentNames.AddUnique(Entry.Name);
	}
}

/**
 * Step 2: this level's components map delta (ComponentOverrides), as loading applies it over the inherited components: the engine's map
 * merge, with the removals, and dropping the overrides of a component no parent level still has (see
 * FEntityMetaDataSavedRecord::ComponentsDelta).
 *
 * Edge cases:
 *   - a record listing components that was not read with its package's classes (FEntityMetaDataRecordDecoded::ExportClasses): resolved as
 *     inheriting every component, with no operation;
 *   - an unreadable delta: resolved as inheriting every component;
 *   - in both, the level is not all composed, and bComponentListUnknown says any component the level added may be missing
 *     (FEntityMetaDataComposedRecord::bComponentListUnknown).
 *
 * Example: Truck_1 changes Body's sort priority and deletes a component Siren: ComponentOverrides.Operations holds Body -> Modified and
 * Siren -> Remove.
 */
void FEntityRecordLevelComposer::ReadComponentOverrides()
{
	// bClassesFilled is false for a record that lists components but was read without its package's export classes. Only a test or a misuse
	// reads a record that way. Nothing can be composed: bComponentListUnknown says "this level's component list is unknown"
	const bool bClassesFilled = LevelRecord.Decoded.ExportClasses.IsSet() || LevelRecord.ComponentsDelta.IsEmpty();
	if (!bClassesFilled)
	{
		// The classes of what a record lists come from its package, never from its bytes (FEntityMetaDataRecordDecoded::ExportClasses)
		UE_LOGF(LogEntity, Warning, "Entity metadata: a '%ls' record was not read with its package's classes; it is resolved as inheriting every component.", *LevelRecord.ClassPath.ToString());
		bAllComposed = false;
		bComponentListUnknown = true;
		for (const FName Name : InheritedComponentNames)
		{
			ComponentOverrides.SavedLevels.Components.Add(Name);
		}
	}
	else if (FString Error; !Record::DecodeComponentsDelta(LevelRecord, InheritedComponentNames, ComponentOverrides.SavedLevels, ComponentOverrides.Operations, &Error))
	{
		UE_LOGF(LogEntity, Warning, "Entity metadata: the components of a '%ls' record are unreadable (%ls); it is resolved as inheriting them all.", *LevelRecord.ClassPath.ToString(), *Error);
		bAllComposed = false;
		bComponentListUnknown = true;
	}
	// What the caller asked to see of this level (the metadata viewer): the operations, then per component what was decided
	if (LevelReport != nullptr)
	{
		LevelReport->Operations = ComponentOverrides.Operations;
		LevelReport->bDeltaRead = bAllComposed;
	}
}

/**
 * Step 3: removes the components this level removes (Remove in ComponentOverrides.Operations) from the inherited ones, with their place in
 * the order and their uncomposed entries; RemovedNames lists them for the composed record.
 *
 * Example: Truck_1 deletes Siren, which P_Truck holds: Siren leaves Components and Order, and RemovedNames holds Siren.
 */
void FEntityRecordLevelComposer::ApplyRemovals()
{
	for (const TPair<FName, EOverriddenPropertyOperation>& Operation : ComponentOverrides.Operations)
	{
		if (Operation.Value == EOverriddenPropertyOperation::Remove)
		{
			RemovedNames.Add(Operation.Key);
			Components.Remove(Operation.Key);
			Order.Remove(Operation.Key);
			RemoveUncomposed(Operation.Key);
		}
	}
}

/**
 * Step 4: composes each component this level adds or changes (Add or Modified in ComponentOverrides.Operations), one at a time, in that
 * map's order: one FComponentLevelComposer each.
 *
 * Edge case: the components are composed in turn, so a component renamed out of the way takes a name no component composed before it has
 * (RecordLoadingRules::MakeFreeComponentName reads Components).
 */
void FEntityRecordLevelComposer::ComposeOwnComponents()
{
	// The components this level adds are appended to the order in this map's order, not in the order of the level's saved Components array.
	// That order only matters for two added components of one key type, where the post-load dedup (KeepOneComponentPerKeyType, the later
	// kept) would pick by it. The editor makes that impossible: it refuses a second component of a key type when a component is added, so a
	// level made in the editor never adds two.
	for (const TPair<FName, EOverriddenPropertyOperation>& Operation : ComponentOverrides.Operations)
	{
		if (Operation.Value == EOverriddenPropertyOperation::Remove)
		{
			continue;
		}
		FComponentLevelComposer(*this, Operation.Key, Operation.Value).Compose();
	}
}

/**
 * Step 5: on an instance, the components this level holds no values of: their subobjects keep the classes the level's package saved them
 * with too (KEB_InstanceSubObjectKeepsSavedClass), with the values the parent levels give them converted by name (ConvertPayload).
 *
 * Skipped:
 *   - on a prefab level;
 *   - a component whose values this level read itself (ComponentsReadWithSavedClasses: the decode applied the saved classes);
 *   - a component without values (no header);
 *   - a component whose subobjects do not keep their saved classes (RecordLoadingRules::GetInheritedSubObjectClasses), or keep none that
 *     differs.
 *
 * Edge cases:
 *   - values that cannot be given the saved classes: the component is unknown (uncomposed) and keeps the inherited values, which are not
 *     what loading reads for the subobjects whose class differs. Its own values are right, so ClearValuesOfUncomposed keeps them
 *     (ComponentsUnknownBySavedClasses), and its readers answer Stale;
 *   - a subobject saved with a class that is not in memory but whose package is on disk (Record::ApplyExportSubObjectClasses): loading would
 *     load that class, whose values the record cannot give, so the level is not represented (bNotRepresentable), as a decoded level in that
 *     case is;
 *   - runs only on an instance level, which no level is composed over (the inherited record is always a prefab level's): an uncomposed
 *     entry made here never reaches a derived level.
 *
 * @todo_sg_metadata mark only the subobject paths whose class differs as unknown, instead of the whole component
 *
 * Example: Truck_1 left Body untouched; map M is saved, then P_Truck changes TanWrapper_0's class to material_tan_v2. Loading keeps the class
 * map M saved (material_tan), so the inherited values are converted into material_tan's payload struct: ConvertPayload from the inherited
 * header to the header with the saved classes. The values converted are the composed values so far (every parent level's overrides), not
 * only the prefab's.
 */
void FEntityRecordLevelComposer::KeepExportClassesOfInheritedComponents()
{
	if (bPrefabLevel)
	{
		return;
	}
	for (TPair<FName, FEntityMetaDataComposedComponent>& Pair : Components)
	{
		const FName ComponentName = Pair.Key;
		FEntityMetaDataComposedComponent& Component = Pair.Value;
		if (ComponentsReadWithSavedClasses.Contains(ComponentName) || !Component.Header.IsSet())
		{
			continue;
		}
		if (RecordLoadingRules::GetInheritedSubObjectClasses(ExportClasses, ComponentName, Component.Class, bPrefabLevel) != Record::EInheritedSubObjectClasses::KeepExportClass)
		{
			continue;
		}
		// A copy on purpose: ConvertPayload reads both the inherited header and the header with the saved classes
		FEntityMetaDataComponentHeader HeaderWithSavedClasses = Component.Header.GetValue();
		bool bSavedClassNotLoaded = false;
		const bool bChanged = Record::ApplyExportSubObjectClasses(ExportClasses, ComponentName, HeaderWithSavedClasses, bSavedClassNotLoaded);
		bNotRepresentable = bNotRepresentable || bSavedClassNotLoaded;
		if (!bChanged)
		{
			continue;
		}
		FInstancedStruct ConvertedPayload;
		if (Record::ConvertPayload(*Component.Class, Component.Header.GetPtrOrNull(), Component.Payload, &HeaderWithSavedClasses, ConvertedPayload))
		{
			Component.Header = MoveTemp(HeaderWithSavedClasses);
			Component.Payload = MoveTemp(ConvertedPayload);
		}
		else
		{
			// The values cannot be given the saved classes: the inherited values the component keeps are not what loading reads
			UE_LOGF(LogEntity, Warning, "Entity metadata: component '%ls' (%ls) could not be read with the classes its level's package saved its subobjects with.", *ComponentName.ToString(), *Component.ClassPath.ToString());
			bAllComposed = false;
			// Listed for ClearValuesOfUncomposed only when this step makes the component unknown: a component already unknown (its own level
			// could not be composed) still loses its values there
			if (!IsUncomposed(ComponentName))
			{
				ComponentsUnknownBySavedClasses.Add(ComponentName);
			}
			AddUncomposed(ComponentName, Component.ClassPath);
		}
	}
}

/**
 * Step 6: the composed record (OutComposed). Moves the composer's state out: called once, last.
 *
 * Steps:
 *   1. The components the level could not compose lose the values they hold (ClearValuesOfUncomposed), before the dedup so that the
 *      shadowed ones are covered too.
 *   2. The post-load dedup, mirrored (RecordLoadingRules::KeepOneComponentPerKeyType): one component per key type on live entities; a
 *      prefab level's default object keeps the others for its derived levels to compose over (ShadowedComponents).
 *   3. The composed record holds the composed components, the nearest level's own removals and the issues compose found, never another
 *      level's bytes or removals.
 *
 * @return Whether every component the level names was composed (bAllComposed).
 */
bool FEntityRecordLevelComposer::Finish(FEntityMetaDataComposedRecord& OutComposed)
{
	// A component the level could not compose holds no values, never the parent level's
	ClearValuesOfUncomposed();

	// Then the post-load dedup, mirrored (RecordLoadingRules::KeepOneComponentPerKeyType): one component per key type on live entities; a
	// prefab level's default object keeps the others for its derived levels to compose over (ShadowedComponents). Matches loading on
	// purpose, see KEB_OneComponentPerKeyTypeAfterLoad in EntityMetaDataKnownEngineBehaviors.h.
	TMap<FName, FEntityMetaDataComposedComponent> Shadowed;
	RecordLoadingRules::KeepOneComponentPerKeyType(Order, Components, Shadowed);

	// The composed record holds the composed components, the nearest level's own removals and the issues compose found, never another
	// level's bytes or removals
	OutComposed = FEntityMetaDataComposedRecord();
	OutComposed.Issues = bNotRepresentable ? EIssue::NotRepresentable : EIssue::None;
	OutComposed.RemovedComponents = MoveTemp(RemovedNames);
	OutComposed.Components = MoveTemp(Components);
	OutComposed.UncomposedComponents = MoveTemp(Uncomposed);
	OutComposed.bComponentListUnknown = bComponentListUnknown;
	if (bPrefabLevel)
	{
		OutComposed.ShadowedComponents = MoveTemp(Shadowed);
		OutComposed.ComponentOrder = MoveTemp(Order);
	}
	return bAllComposed;
}

/** Lists InComponentName in Uncomposed with InClassPath, unless an entry of that name is already there (a name's first entry is kept). */
void FEntityRecordLevelComposer::AddUncomposed(FName InComponentName, const FTopLevelAssetPath& InClassPath, bool bInPlaceholderClass)
{
	if (!Uncomposed.ContainsByPredicate([InComponentName](const FEntityMetaDataUncomposedComponent& Entry) { return Entry.Name == InComponentName; }))
	{
		FEntityMetaDataUncomposedComponent& Entry = Uncomposed.AddDefaulted_GetRef();
		Entry.Name = InComponentName;
		Entry.ClassPath = InClassPath;
		Entry.bPlaceholderClass = bInPlaceholderClass;
	}
}

/** Whether Uncomposed has an entry of InComponentName. */
bool FEntityRecordLevelComposer::IsUncomposed(FName InComponentName) const
{
	return Uncomposed.ContainsByPredicate([InComponentName](const FEntityMetaDataUncomposedComponent& Entry) { return Entry.Name == InComponentName; });
}

/** Removes the uncomposed entries of InComponentName. */
void FEntityRecordLevelComposer::RemoveUncomposed(FName InComponentName)
{
	Uncomposed.RemoveAll([InComponentName](const FEntityMetaDataUncomposedComponent& Entry) { return Entry.Name == InComponentName; });
}

/**
 * Resets the header and the payload of every component of Components that Uncomposed names: a component the level could not compose holds
 * no values. Its values readers then answer Unavailable (unknown), never the parent level's values with Stale.
 *
 * Why: the steps that make a component unknown leave the inherited component of its name in Components as it was, with the parent level's
 * values, which loading reads this level over (or replaces). The cases:
 *   - the level's package has no export of the component's name (ResolveComponentClass);
 *   - the component's class is not in memory, or loading gives it a placeholder class (ResolveComponentClass);
 *   - the inherited component, of a subclass, cannot be converted to this level's class (ResolveClassConflict, ReadOverSubclass);
 *   - the component replaces the inherited one of another class (ReplaceInPlace) and its class has no defaults level (FindParentLevel).
 *
 * Skipped: the components KeepExportClassesOfInheritedComponents made unknown (ComponentsUnknownBySavedClasses): their own values are right.
 *
 * Edge cases:
 *   - the component keeps the inherited class: this level's class is unknown or not in memory at the first two cases, and is not applied
 *     yet at the last two (see the todo below);
 *   - an inherited entry's component already holds no values (the parent level's own pass), unless the inherited record was built by hand:
 *     then it loses them here.
 *
 * Example: P_Truck's mesh component Body draws Mesh1; Truck_1's package saves Body with a class that is not in memory. Body keeps P_Truck's
 * class and is listed uncomposed, without values: a mesh reader of Truck_1 answers Unavailable, not Mesh1 with Stale.
 *
 * @todo_sg_metadata give the component this level's class where it is known (class conflicts)
 */
void FEntityRecordLevelComposer::ClearValuesOfUncomposed()
{
	for (const FEntityMetaDataUncomposedComponent& Entry : Uncomposed)
	{
		if (ComponentsUnknownBySavedClasses.Contains(Entry.Name))
		{
			continue;
		}
		if (FEntityMetaDataComposedComponent* Component = Components.Find(Entry.Name))
		{
			Component->Header.Reset();
			Component->Payload.Reset();
		}
	}
}

/**
 * The inherited record's uncomposed entry of InComponentName; null when there is none or nothing is inherited. Reads the inherited record, not Uncomposed, which this level's removals and the
 * components composed so far have changed.
 */
const FEntityMetaDataUncomposedComponent* FEntityRecordLevelComposer::FindInheritedUncomposed(FName InComponentName) const
{
	return Inherited != nullptr ? Inherited->UncomposedComponents.FindByPredicate([InComponentName](const FEntityMetaDataUncomposedComponent& Entry) { return Entry.Name == InComponentName; }) : nullptr;
}

/**
 * Moves a component's report into the caller's report (FComposeLevelReport::Components) under InComponentName, its name in the composed
 * record; nothing when the caller asked for none.
 */
void FEntityRecordLevelComposer::KeepComponentReport(FName InComponentName, Compose::FComposeLevelReport::FComponent& InOutComponentReport)
{
	if (LevelReport != nullptr)
	{
		LevelReport->Components.Add(InComponentName, MoveTemp(InOutComponentReport));
	}
}

FComponentLevelComposer::FComponentLevelComposer(FEntityRecordLevelComposer& InEntityRecordLevelComposer, FName InSavedComponentName, EOverriddenPropertyOperation InOperation)
	: Level(InEntityRecordLevelComposer)
	, SavedComponentName(InSavedComponentName)
	, Operation(InOperation)
	, ComponentName(InSavedComponentName)
	, Entry(InEntityRecordLevelComposer.ComponentOverrides.SavedLevels.Components.FindChecked(InSavedComponentName))
	, bSavedWithoutValues(Entry.Header.IsEmpty() && Entry.Payload.IsEmpty())
{
	ComponentReport.SavedName = InSavedComponentName;
	ComponentReport.Operation = InOperation;
}

/** Composes the component (RunSteps), then keeps its report under its name in the composed record, whatever the steps decided. */
void FComponentLevelComposer::Compose()
{
	RunSteps();
	// Every component the level adds or changes is reported, whatever its steps decided
	Level.KeepComponentReport(ComponentName, ComponentReport);
}

/**
 * The steps of the component, in order, until one ends it (see FComponentLevelComposer).
 *
 * Why two functions (Compose and RunSteps): each step ends RunSteps with a plain return, and Compose keeps the report with one call on
 * every path.
 */
void FComponentLevelComposer::RunSteps()
{
	// The class loading creates the component with: its export's, after redirects
	if (ResolveComponentClass() == EComponentStep::Stop)
	{
		return;
	}
	// A class other than the inherited component of its name: replaced in place, renamed out of the way, left out, or read over the inherited one
	if (ResolveClassConflict() == EComponentStep::Stop)
	{
		return;
	}
	// Read over an inherited component a parent level could not compose: the component stays unknown
	if (IsOverUnknownInherited())
	{
		UE_LOGF(LogEntity, Verbose, "Entity metadata: component '%ls' (%ls) is read over an inherited component a parent level could not compose; it stays unknown.", *ComponentName.ToString(), *ExportClassPath.ToString());
		// A parent level's entry of this name, copied with the inherited ones, is kept (AddUncomposed keeps a name's first entry). Without
		// one, the component is listed under its name with the inherited component's class, or this level's when no inherited component
		// has the name (a parent level's component list could not be read, bComponentListUnknown)
		MarkUnknown(InheritedComponent != nullptr ? InheritedComponent->ClassPath : ExportClassPath);
		return;
	}
	// What the level's bytes are read over: a converted inherited component, the inherited component, or the class's defaults level
	if (FindParentLevel() == EComponentStep::Stop)
	{
		return;
	}
	// The values: inherited as they are when saved without values, else this level's bytes decoded over the parent level
	if (ReadComponentValues() == EComponentStep::Stop)
	{
		return;
	}
	// A value saved before the record rules recorded its property: stale until the level is saved again
	MarkStaleFields();
	// The component in Components, at its place in the components array
	Place();
}

/**
 * Step 4.1: the class loading creates the component with (Class, ClassPath, ExportClassPath): its export's class, after the instance-only
 * class redirects and the class redirects.
 *
 * Why: classes are not in the bytes. An entry stands for the component the level's package saves under its name, whose class is that
 * export's class (FEntityMetaDataRecordDecoded::ExportClasses).
 *
 * Ends the component when:
 *   - the package has no export of its name: unknown, with no class;
 *   - an instance-only redirect removes its class: left out, as loading drops it;
 *   - its class no longer exists:
 *     - loading gives it a placeholder class: unknown, flagged as a placeholder;
 *     - loading drops it: left out;
 *   - its class is not in memory: unknown.
 *
 * Example: Truck_1's package saves Body as an export of the mesh class: Class is the mesh class.
 */
EComponentStep FComponentLevelComposer::ResolveComponentClass()
{
	// Classes are not in the bytes: an entry stands for the component the level's package saves under its name, whose class is that
	// export's class (FEntityMetaDataRecordDecoded::ExportClasses)
	const FSoftClassPath* ExportClass = Level.ExportClasses.FindComponentClass(SavedComponentName);
	ExportClassPath = ExportClass != nullptr ? ExportClass->GetAssetPath() : FTopLevelAssetPath();
	// The report names the saved class from here on; the resolved class replaces it once the component is composed (ReadComponentValues)
	ComponentReport.ClassPath = ExportClassPath;
	if (ExportClassPath.IsNull())
	{
		// No export of that name in the level's package: the record says nothing of its class
		UE_LOGF(LogEntity, Warning, "Entity metadata: component '%ls' of a '%ls' record is not among its package's objects; it is left out.", *ComponentName.ToString(), *Level.LevelRecord.ClassPath.ToString());
		return MarkUnknown(FTopLevelAssetPath());
	}
	// The class loading creates the component with, in two lookups for two kinds of redirect (FindExportClassOnLoad):
	//   - GetExportClassPathOnLoad: the instance-only class redirects, which apply only to an object a package saves (an export), on the
	//     class path its export table names;
	//   - FindClassFollowingRedirects: the class of that path in memory, after the regular class redirects and Verse rebuilds.
	const RecordLoadingRules::FExportClassOnLoad OnLoad = RecordLoadingRules::FindExportClassOnLoad(ExportClassPath);
	if (OnLoad.bRemovedOnLoad)
	{
		// Loading never creates the component: an instance-only redirect removes its class.
		//   - Add: a dropped added component is simply absent on load (measured), so it is left out and the level stays representable.
		//   - Modified: reached only when an inherited component of the name survives, of a class the redirect does not remove. In the usual
		//     case the parent level's own component has the removed class too: loading drops it at the parent level as well, and this level's
		//     overrides of it are dropped with it before this step (ReadComponentOverrides: a component no parent level still has). Measured
		//     by Parity.ClassRedirectKinds, kind InstanceOnlyRemovedModified: loading drops the mesh, and so does the metadata. What loading
		//     keeps when the inherited component survives is not measured, so the level is not representable.
		// @todo_sg_metadata measure the Modified case with a Parity.ClassRedirectKinds variant where the inherited component's class survives
		// the instance-only redirect, then record what loading gives.
		UE_LOGF(LogEntity, Verbose, "Entity metadata: component '%ls' names class '%ls', which an instance-only redirect removes; it is left out, as loading drops it.", *ComponentName.ToString(), *ExportClassPath.ToString());
		// An Add that replaced the inherited component of its name in place (ComponentsReplacingInherited): loading never instances the
		// inherited one there, so leaving the Add out would leave the inherited component in the record. Not represented.
		// Example: a prefab P_Truck has a mesh component Body; Truck_1, an instance of P_Truck, deletes Body and adds an armored mesh
		// component of another class, also named Body, so Truck_1's ComponentsReplacingInherited is { Body }. An instance-only redirect then
		// removes the armored class: loading drops Truck_1's Body, and does not instance P_Truck's Body in its place either (the replaced
		// component, RecordLoadingRules::DecideComponentClassConflict, ReplaceInPlace). Leaving the Add out here would keep P_Truck's Body, with
		// P_Truck's values, in Truck_1's record, so the level is marked not representable.
		// Only while a component of the name is still inherited, or may be (the inherited component list is unknown): the list was saved with
		// Truck_1, and P_Truck may have deleted its Body since. Then loading has no Body at all, and leaving the Add out gives the same.
		// Compose.ReplacementOfRemovedClass checks the three cases: listed as replacing and Body inherited, not representable; listed but no
		// Body inherited any more, representable without Body; not listed, representable.
		// @todo_sg_metadata drop the inherited component of the name instead (from Level.Components and Level.Order), as loading does
		const bool bReplacedInherited = Level.LevelRecord.Decoded.ComponentsReplacingInherited.Contains(SavedComponentName) && (Level.InheritedComponentNames.Contains(SavedComponentName) || Level.bComponentListUnknown);
		Level.bNotRepresentable = Level.bNotRepresentable || Operation != EOverriddenPropertyOperation::Add || bReplacedInherited;
		return MarkLeftOut();
	}
	Class = OnLoad.Class;
	ClassPath = OnLoad.ClassPath;
	// A placeholder class in memory is not the class: an earlier load created it for a class it could not find, which loading still
	// cannot find (as HierarchyLoadingRules::DecideClassLoadResult decides for an entity's class)
	if (Class != nullptr && UE::FPropertyBagRepository::IsPropertyBagPlaceholderType(Class))
	{
		Class = nullptr;
	}
	if (Class != nullptr)
	{
		return EComponentStep::Continue;
	}
	const bool bDroppedOnLoad = RecordLoadingRules::IsComponentDroppedOnLoad(ClassPath);
	if (bDroppedOnLoad && RecordLoadingRules::IsMissingClassReplacedByPlaceholder(ClassPath))
	{
		// Loading keeps the component with a placeholder class whose values the record cannot read: it stays unresolved, flagged as a
		// placeholder, never left out or given values. Not a stale record: saving the package again writes the same
		UE_LOGF(LogEntity, Verbose, "Entity metadata: component '%ls' names class '%ls', which no longer exists; loading gives it a placeholder class, so it is unresolved.", *ComponentName.ToString(), *ExportClassPath.ToString());
		return MarkUnknown(ExportClassPath, /*bInPlaceholderClass*/ true);
	}
	if (bDroppedOnLoad)
	{
		UE_LOGF(LogEntity, Verbose, "Entity metadata: component '%ls' names class '%ls', which no longer exists; it is left out, as loading drops it.", *ComponentName.ToString(), *ExportClassPath.ToString());
		// As for a class an instance-only redirect removes: an in-place replacement left out would leave the inherited component, while a
		// component of the name is still inherited or may be (the inherited component list is unknown)
		// @todo_sg_metadata drop the inherited component of the name instead, as loading does
		if (Level.LevelRecord.Decoded.ComponentsReplacingInherited.Contains(SavedComponentName) && (Level.InheritedComponentNames.Contains(SavedComponentName) || Level.bComponentListUnknown))
		{
			Level.bNotRepresentable = true;
		}
		return MarkLeftOut();
	}
	UE_LOGF(LogEntity, Warning, "Entity metadata: component '%ls' names class '%ls', which is not in memory; it is left out.", *ComponentName.ToString(), *ExportClassPath.ToString());
	return MarkUnknown(ExportClassPath);
}

/**
 * Step 4.2: how this level's component meets the inherited component of its name (InheritedComponent, Conflict), when their classes differ:
 * RecordLoadingRules::DecideComponentClassConflict.
 *
 * Why: matches loading on purpose, see KEB_ArchetypeByClassAndName and KEB_ReinstancingPairsComponentsByNameOnly in
 * EntityMetaDataKnownEngineBehaviors.h.
 *
 * Results:
 *   - None: no inherited component of the name, or one of the same class;
 *   - ReadOverSubclass: the inherited component, of a subclass of this level's class, converted to this level's class (ConvertedParent);
 *     unknown when it cannot be converted;
 *   - ReplaceInPlace: replaces the inherited component, from its class defaults (InheritedComponent null);
 *   - Rename: added on an instance under a name the inherited level has gained since: moved to a free name (ComponentName changes,
 *     SavedComponentName stays; InheritedComponent null);
 *   - LeaveOut: left out;
 *   - ReadAsInheritedClass: read with the inherited component's class.
 * The report says the class was replaced for ReadOverSubclass, ReplaceInPlace and Rename.
 *
 * Example: Truck_1 added a component Horn, and P_Truck has since gained a Horn of another class: Rename, Truck_1's Horn becomes Horn_0.
 */
EComponentStep FComponentLevelComposer::ResolveClassConflict()
{
	// A component whose class differs from the inherited one of its name: replaced in place, renamed out of the way, left out, or read
	// over the inherited one (RecordLoadingRules::DecideComponentClassConflict). Matches loading on purpose, see KEB_ArchetypeByClassAndName
	// and KEB_ReinstancingPairsComponentsByNameOnly in EntityMetaDataKnownEngineBehaviors.h.
	InheritedComponent = Level.Components.Find(ComponentName);
	Conflict = RecordLoadingRules::DecideComponentClassConflict(InheritedComponent, *Class, Operation, Level.LevelRecord.Decoded.ComponentsReplacingInherited.Contains(ComponentName), Level.bPrefabLevel);
	if (InheritedComponent != nullptr && (Conflict == RecordLoadingRules::EComponentClassConflict::ReadOverSubclass || Conflict == RecordLoadingRules::EComponentClassConflict::ReplaceInPlace || Conflict == RecordLoadingRules::EComponentClassConflict::Rename))
	{
		ComponentReport.bClassReplaced = true;
		ComponentReport.InheritedClassPath = InheritedComponent->ClassPath;
	}
	switch (Conflict)
	{
	case RecordLoadingRules::EComponentClassConflict::None:
		break;
	case RecordLoadingRules::EComponentClassConflict::ReadOverSubclass:
		// DecideComponentClassConflict returns ReadOverSubclass and ReadAsInheritedClass only for an inherited component
		check(InheritedComponent != nullptr);
		bConvertedParent = InheritedComponent->Header.IsSet() && Record::Private::ConvertComponentLevelToClass(*Class, InheritedComponent->Header.GetPtrOrNull(), InheritedComponent->Payload, ConvertedParent);
		if (!bConvertedParent)
		{
			UE_LOGF(LogEntity, Warning, "Entity metadata: component '%ls' (%ls) could not be read over its inherited component of class '%ls'.", *ComponentName.ToString(), *ExportClassPath.ToString(), *InheritedComponent->ClassPath.ToString());
			return MarkUnknown(ExportClassPath);
		}
		break;
	case RecordLoadingRules::EComponentClassConflict::ReplaceInPlace:
		InheritedComponent = nullptr;
		break;
	case RecordLoadingRules::EComponentClassConflict::Rename:
		ComponentName = RecordLoadingRules::MakeFreeComponentName(ComponentName, Level.Components, Level.ComponentOverrides.SavedLevels.Components);
		InheritedComponent = nullptr;
		break;
	case RecordLoadingRules::EComponentClassConflict::LeaveOut:
		return MarkLeftOut();
	case RecordLoadingRules::EComponentClassConflict::ReadAsInheritedClass:
		check(InheritedComponent != nullptr);
		Class = InheritedComponent->Class;
		ClassPath = InheritedComponent->ClassPath;
		break;
	}
	return EComponentStep::Continue;
}

/**
 * Step 4.3: whether this level's component is read over an inherited component a parent level could not compose: it then stays unknown,
 * with its uncomposed entry.
 *
 * Why: loading reads this level over the parent level's values, which the record lacks, never over class defaults.
 *
 * The two forms of an inherited component a parent level could not compose:
 *   - no values: an inherited component with no header, listed in the parent's uncomposed entries. Compose leaves every component it could
 *     not compose without values (FComponentLevelComposer::DecodeOwnValues, FEntityRecordLevelComposer::ClearValuesOfUncomposed);
 *   - no component: a parent level that added the component and could not compose it at all (no export of its name in its package, no
 *     defaults level for its class) lists it uncomposed with no component. This level's component of that name folds onto it on load
 *     (KEB_ArchetypeByClassAndName), so it is unknown too.
 * A record built by hand (a test) may still give an inherited component values next to an uncomposed entry of its name: it is unknown too,
 * values or not (the parent's entry is enough).
 *
 * Exception to the second form: this level saved the component as replacing the inherited component of its name
 * (ComponentsReplacingInherited), which loading creates from class defaults, and the parent's entry names a class other than this level's.
 * The replacing list was written against the parent's class at the time: with that class unknown or the same as this level's, loading may
 * fold onto the parent's component, so it stays unknown.
 *
 * Edge cases:
 *   - a parent level whose component list could not be read sets bComponentListUnknown (FEntityMetaDataComposedRecord::bComponentListUnknown):
 *     any component it added may be missing from the inherited ones, so a component this level adds under a name no inherited component
 *     has is unknown too;
 *   - the parent levels' entries are read from the inherited record (FEntityRecordLevelComposer::FindInheritedUncomposed), not from the
 *     level's Uncomposed, which this level's removals and components composed before this one have changed.
 *
 * Examples, with a prefab P_Truck whose mesh component is Body, and Truck_1, an instance of P_Truck:
 *   - Example 1 (no values): P_Truck's Body could not be decoded; Truck_1 changes Body's sort priority. Read over class defaults, Body
 *     would answer the class's mesh where loading draws P_Truck's.
 *
 *   - Example 2 (a parent level's values in a record built by hand): prefab P_Base's mesh Body draws MeshA; P_Truck, deriving from P_Base,
 *     sets MeshB, and a test builds P_Truck's composed record with Body holding MeshA and listed uncomposed; Truck_1 changes Body's sort
 *     priority. Read over the kept values, Body would answer MeshA where loading draws MeshB.
 *
 *   - Example 3 (no component): P_Truck added Body, but its package lacks Body's export (Body uncomposed, no component); Truck_1, whose
 *     components map is written whole, adds Body. Read over class defaults, Body would answer the class's mesh where loading folds Truck_1's
 *     Body onto P_Truck's.
 *
 *   - Example 4 (an unknown component list): P_Truck's components delta cannot be decoded (P_Truck's composed record has
 *     bComponentListUnknown set; Body, which P_Truck added, is missing from the inherited components), and Truck_1 adds Body: loading folds
 *     Truck_1's Body onto P_Truck's.
 */
bool FComponentLevelComposer::IsOverUnknownInherited() const
{
	const FEntityMetaDataUncomposedComponent* InheritedUncomposed = Level.FindInheritedUncomposed(ComponentName);
	const bool bInheritedUncomposed = InheritedUncomposed != nullptr;
	// A parent level whose component list could not be read may have added a component of this name, of a class no record names
	const bool bInheritedComponentListUnknown = Level.Inherited != nullptr && Level.Inherited->bComponentListUnknown;
	const FTopLevelAssetPath& LevelClassPath = ClassPath;
	const bool bReplacesOtherKnownClass = InheritedUncomposed != nullptr && !InheritedUncomposed->ClassPath.IsNull() && InheritedUncomposed->ClassPath != ExportClassPath && InheritedUncomposed->ClassPath != LevelClassPath && Level.LevelRecord.Decoded.ComponentsReplacingInherited.Contains(ComponentName);
	const bool bOverUncomposedWithoutComponent = InheritedComponent == nullptr && (bInheritedUncomposed || bInheritedComponentListUnknown) && Conflict == RecordLoadingRules::EComponentClassConflict::None && !bReplacesOtherKnownClass;
	// The first form (an inherited component without values), then the second (no component). bInheritedUncomposed: in a composed record an
	// inherited component with an uncomposed entry has no header already (ClearValuesOfUncomposed; the one exception,
	// ComponentsUnknownBySavedClasses, is made on an instance level, which no level is composed over), so the clause is needed only for a
	// record built by hand that gives such a component values
	return (InheritedComponent != nullptr && (!InheritedComponent->Header.IsSet() || bInheritedUncomposed)) || bOverUncomposedWithoutComponent;
}

/**
 * Step 4.4: what this level's bytes for the component are read over (ParentHeader, ParentPayload), the first that applies:
 *   1. the inherited component converted to this level's class (ReadOverSubclass);
 *   2. the inherited component of the same class and name (bFoldsOntoInherited);
 *   3. the class's defaults level.
 *
 * Ends the component as unknown when none applies: the class's defaults level could not be built.
 *
 * Edge case: a component this level added folds onto an inherited component of the same name and class too (2), as loading merges them.
 * It happens in the editor: Truck_1 adds light_component_0, then P_Truck adds its own light_component_0. Loading makes P_Truck's
 * light_component_0 the archetype of Truck_1's, so Truck_1's values are read over P_Truck's.
 *
 * Examples:
 *   - Truck_1's Body is read over P_Truck's Body (2);
 *   - a component Horn that Truck_1 adds, which P_Truck lacks, is read over the defaults level of Horn's class (3).
 */
EComponentStep FComponentLevelComposer::FindParentLevel()
{
	// A component folds onto the inherited component of the same class and name, which loading makes its archetype
	// (FindArchetypeFromRequiredInfoImpl), whether this level modified or added it: an added component merges with an inherited one of
	// its name and class (KEB_ArchetypeByClassAndName). Any other component starts from its class defaults.
	bFoldsOntoInherited = InheritedComponent != nullptr && InheritedComponent->Header.IsSet();
	if (bConvertedParent)
	{
		ParentHeader = &ConvertedParent.Header;
		ParentPayload = &ConvertedParent.Payload;
	}
	else if (bFoldsOntoInherited)
	{
		ParentHeader = &InheritedComponent->Header;
		ParentPayload = &InheritedComponent->Payload;
	}
	else if (const Record::FComponentLevel* Defaults = Record::GetDefaultsLevel(*Class))
	{
		ParentHeader = &Defaults->Header;
		ParentPayload = &Defaults->Payload;
	}
	if (ParentHeader == nullptr)
	{
		// Nothing to read the level over (the class's defaults level could not be built): the values are not read, the component is unknown
		UE_LOGF(LogEntity, Warning, "Entity metadata: component '%ls' (%ls) could not be resolved: its class's defaults could not be read.", *ComponentName.ToString(), *ExportClassPath.ToString());
		return MarkUnknown(ExportClassPath);
	}
	return EComponentStep::Continue;
}

/**
 * Step 4.5: the component's values at this level (ComposedComponent), in this level's class: what it inherits when it was saved without
 * values, else its own bytes decoded over the parent level (DecodeOwnValues).
 *
 * Steps:
 *   1. The class: the one loading creates the component with (ClassPath); the report names it from here on.
 *   2. What the inherited component lacked stays lacking (StaleFields, UnrecordedSavedValuesOfAllLevels), except what this level sets itself
 *      (RemoveStaleFieldsSetAtLevel, in DecodeOwnValues).
 *   3. Saved without values (see BuildEntityRecord): the parent level's header and payload as they are. Else DecodeOwnValues, which leaves
 *      the component without values (no header, an empty payload) when the decode fails.
 *
 * Example: Truck_1 lists Body without values: Truck_1's Body is P_Truck's Body, with P_Truck's Body's stale fields.
 */
EComponentStep FComponentLevelComposer::ReadComponentValues()
{
	ComposedComponent.ClassPath = ClassPath;
	ComposedComponent.Class = Class;
	ComponentReport.ClassPath = ComposedComponent.ClassPath;
	// What the inherited component lacked stays lacking, except what this level sets itself (RemoveStaleFieldsSetAtLevel, in DecodeOwnValues)
	if (InheritedComponent != nullptr)
	{
		ComposedComponent.StaleFields = InheritedComponent->StaleFields;
		ComposedComponent.UnrecordedSavedValuesOfAllLevels = InheritedComponent->UnrecordedSavedValuesOfAllLevels;
	}
	if (!bSavedWithoutValues)
	{
		return DecodeOwnValues();
	}
	// Saved without values (see BuildEntityRecord): the component holds what it inherits
	ComposedComponent.Header = *ParentHeader;
	ComposedComponent.Payload = *ParentPayload;
	ComponentReport.bSavedWithoutValues = true;
	return EComponentStep::Continue;
}

/**
 * Step 4.5, the decode: the component's values read from this level's own bytes, decoded over the parent level (ParentHeader,
 * ParentPayload) by Record::DecodeComponentLevel, into ComposedComponent; bReadOwnValues when they could be read.
 *
 * Steps once decoded:
 *   1. NotRepresentable when the decoded level is (FComponentLevel::bNotRepresentable).
 *   2. Read with the classes the level's package saved the subobjects with: listed in ComponentsReadWithSavedClasses, which
 *      KeepExportClassesOfInheritedComponents then skips (the decode already applied the saved subobject classes).
 *   3. The stale fields lose what this level sets itself (RemoveStaleFieldsSetAtLevel).
 *   4. For the caller's report only: what this level sets (CollectPropertyPathsSetAtLevel, IsPayloadSetWhole), and its new subobjects.
 *   5. The level's own unrecorded saved values join those of every level (UnrecordedSavedValuesOfAllLevels).
 *
 * Edge cases:
 *   - the bytes are read under SavedComponentName, the name the level's package saved the component with, even when compose renamed it;
 *   - the decode fails (a class its values name is missing, or its bytes are unreadable): the component is unknown and goes on without
 *     values (no header, an empty payload), in this level's class, and its uncomposed entry stays (Place). The same whatever it was read
 *     over: the inherited component (bFoldsOntoInherited), a converted parent level, or the class's defaults level. Its readers then answer
 *     Unavailable, never the parent level's values.
 *
 * Example: Truck_1 sets Body's sort priority: Truck_1's Body is P_Truck's Body with Truck_1's sort priority, and the sort priority leaves
 * Body's stale fields.
 */
EComponentStep FComponentLevelComposer::DecodeOwnValues()
{
	Record::FComponentLevel DecodedComponentLevel;
	// Looked up under the name the level's package saved the component with, even when compose renamed it
	const Record::EInheritedSubObjectClasses InheritedClasses = RecordLoadingRules::GetInheritedSubObjectClasses(Level.ExportClasses, SavedComponentName, Class, Level.bPrefabLevel);
	if (FString Error; !Record::DecodeComponentLevel(*Class, Entry.Header, Entry.Payload, ParentHeader->GetPtrOrNull(), *ParentPayload, Level.ExportClasses, SavedComponentName, InheritedClasses, Level.OwnTables, DecodedComponentLevel, &Error))
	{
		UE_LOGF(LogEntity, Warning, "Entity metadata: component '%ls' (%ls) could not be resolved: a class its values name is missing, or its bytes are unreadable (%ls).", *ComponentName.ToString(), *ExportClassPath.ToString(), *Error);
		MarkUnknown(ExportClassPath);
		// Whatever it was read over (the inherited component, a converted parent level or the class's defaults level), the component goes on
		// without values (no header, an empty payload), in this level's class, its uncomposed entry kept. Never the parent level's values:
		// loading reads this level's values over them, which the record does not have
		return EComponentStep::Continue;
	}
	Level.bNotRepresentable = Level.bNotRepresentable || DecodedComponentLevel.bNotRepresentable;
	if (InheritedClasses == Record::EInheritedSubObjectClasses::KeepExportClass)
	{
		Level.ComponentsReadWithSavedClasses.Add(ComponentName);
	}
	RemoveStaleFieldsSetAtLevel(DecodedComponentLevel, ComposedComponent.StaleFields);
	if (Level.LevelReport != nullptr)
	{
		CollectPropertyPathsSetAtLevel(DecodedComponentLevel, ComponentReport.SetPaths);
		ComponentReport.bWholeComponent = IsPayloadSetWhole(DecodedComponentLevel);
		ComponentReport.NewSubObjects = DecodedComponentLevel.NewSubObjects;
	}
	// The level's own list of unrecorded saved values: a decoded header holds only its own level's list, never the parent level's. AddUnique:
	// the list starts from the inherited levels' hashes (ReadComponentValues), so a hash can already be there
	if (const FEntityMetaDataSavedComponentHeader* LevelHeader = DecodedComponentLevel.Header.GetPtrOrNull())
	{
		for (const uint32 Hash : LevelHeader->UnrecordedSavedValues)
		{
			ComposedComponent.UnrecordedSavedValuesOfAllLevels.AddUnique(Hash);
		}
	}
	ComposedComponent.Header = MoveTemp(DecodedComponentLevel.Header);
	ComposedComponent.Payload = MoveTemp(DecodedComponentLevel.Payload);
	bReadOwnValues = true;
	return EComponentStep::Continue;
}

/**
 * Step 4.6: adds to the component's stale fields the values its level saved before the record rules recorded their property
 * (Compose::CollectStaleFields); the level is then not all composed.
 *
 * Why: loading has the value and the record does not, so it may differ from loading until the level is saved again (StaleFields; the entity
 * is flagged StaleRecord).
 *
 * Asked only of values read from the level's own bytes (bReadOwnValues): CollectStaleFields is asked only of a header read from a level's
 * own bytes.
 *
 * Example, with a prefab P_Truck whose mesh component is Body:
 *   - Step 1: P_Truck saves Body with CastShadow off, while the record rules do not record CastShadow: the record holds no CastShadow value.
 *   - Step 2: the record rules record CastShadow from now on.
 *   - Step 3: composing P_Truck, Body's stale fields get CastShadow. Loading reads off; the record has no value until P_Truck is saved
 *     again.
 */
void FComponentLevelComposer::MarkStaleFields()
{
	// A value saved before the record rules recorded its property: loading has it and the record does not, so it may differ from loading
	// until the level is saved again (StaleFields; the entity is flagged StaleRecord)
	TArray<FEntityMetaDataRecordPath> RecordedSince;
	if (bReadOwnValues && ComposedComponent.Header.IsSet() && Compose::CollectStaleFields(*Class, ComposedComponent.Header.GetPtrOrNull(), RecordedSince))
	{
		UE_LOGF(LogEntity, Verbose, "Entity metadata: component '%ls' (%ls) holds a value the record rules record since the record was written; the record is stale until its package is saved again.", *ComponentName.ToString(), *ExportClassPath.ToString());
		Level.bAllComposed = false;
		for (const FEntityMetaDataRecordPath& Path : RecordedSince)
		{
			ComposedComponent.StaleFields.AddUnique(Path);
		}
	}
}

/**
 * Step 4.7: puts the composed component in the level's Components under its name, replacing the inherited component of that name, at its
 * place in the components array; drops its uncomposed entry when its values are known.
 *
 * The uncomposed entry:
 *   - dropped when the values were read from the level's bytes (bReadOwnValues), or the component was saved without values;
 *   - kept when the decode failed (the component goes in without values, replacing the inherited component of its name if any).
 *
 * Edge cases:
 *   - InheritedComponent points into Components, which the add may change: it is reset with the parent level's pointers;
 *   - a component that goes in without values keeps the stale fields it inherited (ReadComponentValues). No reader uses them: a values
 *     reader of a component without payload answers Unavailable and clears them, and the uncomposed entry already makes the entity's other
 *     reads Stale. Only the metadata viewer and the dev commands show them.
 *
 * Example: Truck_1's Body replaces P_Truck's Body in Components and keeps its place in the order.
 */
void FComponentLevelComposer::Place()
{
	// The component is known now: drop the unknown entry the parent level gave it
	if (bReadOwnValues || bSavedWithoutValues)
	{
		Level.RemoveUncomposed(ComponentName);
	}
	// The component's place in the components array (RecordLoadingRules::PlaceInComponentOrder). An inherited component keeps its inherited
	// place even when the level saved its Components array whole, which may order the components otherwise: with components of one key type
	// on the entity, the post-load dedup (KeepOneComponentPerKeyType, the later kept) could then keep another one than loading. Not known to
	// be a real case: live entities keep one component per key type, and the editor refuses a second at add time
	// @todo_sg_metadata validate the case first (a whole Components array save reordering components of one key type), as we are not sure it
	// is a real case; if real, rebuild the order from the saved array when it is saved whole (IsObjectArraySavedWhole), checking
	// ShadowedComponents, with a Parity.ComponentStructure case.
	RecordLoadingRules::PlaceInComponentOrder(ComponentName, InheritedComponent != nullptr, Level.Order);
	Level.Components.Add(ComponentName, MoveTemp(ComposedComponent));
	InheritedComponent = nullptr;
	ParentHeader = nullptr;
	ParentPayload = nullptr;
}

/**
 * Leaves the component unknown: listed in the level's Uncomposed under its name with InClassPath, reported unreadable, never given values by
 * this step. Returns EComponentStep::Stop, which ends the component; the caller logs why, at its own verbosity.
 *
 * Edge cases:
 *   - the level is then not all composed, except for a placeholder class (bInPlaceholderClass): loading keeps the component with a class
 *     whose values the record cannot read, and saving the package again writes the same, so the record is not stale;
 *   - DecodeOwnValues does not end the component: it goes on without values to Place, which keeps the entry;
 *   - an inherited component of the name that stays in Components loses its values at the end of the level
 *     (FEntityRecordLevelComposer::ClearValuesOfUncomposed).
 *
 * Example: Truck_1's package has no export named Body: Body is listed uncomposed with no class.
 */
EComponentStep FComponentLevelComposer::MarkUnknown(const FTopLevelAssetPath& InClassPath, bool bInPlaceholderClass)
{
	if (!bInPlaceholderClass)
	{
		Level.bAllComposed = false;
	}
	Level.AddUncomposed(ComponentName, InClassPath, bInPlaceholderClass);
	ComponentReport.bUnreadable = true;
	return EComponentStep::Stop;
}

/**
 * Leaves the component out, as loading drops it: not added to Components, no uncomposed entry, reported left out. Returns
 * EComponentStep::Stop, which ends the component; the caller logs why.
 */
EComponentStep FComponentLevelComposer::MarkLeftOut()
{
	ComponentReport.bLeftOut = true;
	return EComponentStep::Stop;
}

} // namespace

bool Compose::ComposeEntityRecordLevel(const FEntityMetaDataComposedRecord* InInherited, const FEntityMetaDataSavedRecord& InLevelRecord, FEntityMetaDataComposedRecord& OutComposed, bool bInPrefabLevel, FComposeLevelReport* OutReport)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EntityMetaData::ComposeEntityRecordLevel);
	// Generated structs and defaults levels are held while the record is composed: what would free them waits
	const FMetaDataUseScope UseScope;
	FEntityRecordLevelComposer Composer(InInherited, InLevelRecord, bInPrefabLevel, OutReport);
	// The inherited components, their order and what the parent levels could not compose; NotRepresentable carried down, and set by an
	// export a class redirect renames on load
	Composer.StartFromInherited();
	// This level's components map delta; every component inherited when the delta is unreadable or read without its package's classes
	Composer.ReadComponentOverrides();
	// The components this level removes
	Composer.ApplyRemovals();
	// Each component this level adds or changes
	Composer.ComposeOwnComponents();
	// On an instance, the inherited components this level holds no values of keep the classes its package saved their subobjects with
	Composer.KeepExportClassesOfInheritedComponents();
	// One component per key type (the shadowed ones kept on a prefab level), and the composed record
	return Composer.Finish(OutComposed);
}

bool Compose::CollectStaleFields(const UClass& InComponentClass, const FEntityMetaDataComponentHeader* InHeader, TArray<FEntityMetaDataRecordPath>& OutPaths)
{
	OutPaths.Reset();
	if (InHeader == nullptr || InHeader->UnrecordedSavedValues.IsEmpty())
	{
		return false;
	}
	const TArray<uint32>& Unrecorded = InHeader->UnrecordedSavedValues;
	// Empty when the component has no payload struct: a subobject class not in memory, or the component class replaced by a newer version
	// (Generated::GetPayloadStruct). Nothing is then listed: such a header never comes from a decode that succeeded, which needs the payload
	// struct, and a gone subobject class is reported by the compose itself
	const TMap<uint32, FEntityMetaDataRecordPath>& Recorded = Generated::Private::GetRecordedPathsByHash(InComponentClass, *InHeader);
	// Written with edited values while the class had no rules: anything the rules record now may be among them, so every recorded path is
	// listed as recorded since the save
	if (!Recorded.IsEmpty() && Unrecorded.Contains(Generated::GetNoRecordRulesMarker()))
	{
		for (const TPair<uint32, FEntityMetaDataRecordPath>& Pair : Recorded)
		{
			OutPaths.AddUnique(Pair.Value);
		}
		return !OutPaths.IsEmpty();
	}
	for (const uint32 Hash : Unrecorded)
	{
		if (const FEntityMetaDataRecordPath* Path = Recorded.Find(Hash))
		{
			OutPaths.AddUnique(*Path);
		}
	}
	return !OutPaths.IsEmpty();
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
