// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRules.h"

#if WITH_EDITORONLY_DATA

#include "Algo/Reverse.h"
#include "Assets/AssetTypes.h"
#include "Component.h"
#include "Entity.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsPrivate.h"
#include "MetaData/Rules/EntityMetaDataRecordRules.h"
#include "MetaData/Write/EntityMetaDataRecordWriter.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidationPrivate.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRulesInternal.h"
#include "MetaData/Record/EntityMetaDataAssetPaths.h"
#include "MetaData/Record/EntityMetaDataComponentLevel.h"
#include "MetaData/Record/EntityMetaDataComponentLevelPrivate.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/CoreRedirects.h"
#include "UObject/ObjectKey.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PackageStructuredMetadata.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"
#include "VerseString.h"

namespace UE::EntityMetaData
{

/**
 * GetComponentKeyClass without the cache, for a class not replaced by a newer version: verse::component::GetComponentKeyType, the
 * immediate subclass of verse::component that InClass derives from (<castable> and <final_super>). Null for a class that is not a
 * component, and for verse::component itself, which has no key class.
 *
 * Example: the truck mesh class Valet_BasicTruck_Monster_Proto of the VersePrototypeAssets plugin, a Verse asset mesh class derived from
 * mesh_component, has the key class mesh_component (<final_super>, derived directly from component). A cube mesh component has the same
 * key class, so an entity holding both keeps only one (KEB_OneComponentPerKeyTypeAfterLoad).
 */
static const UClass* ComputeKeyClass(const UClass& InClass)
{
	if (!InClass.IsChildOf(verse::component::StaticClass()) || &InClass == verse::component::StaticClass())
	{
		return nullptr;
	}
	return verse::component::GetComponentKeyType(TSubclassOf<verse::component>(const_cast<UClass*>(&InClass)));
}

/** The entity's Components array property, whose elements the override system records operations on. */
static const FProperty* GetComponentsProperty()
{
	return verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetComponentsPropertyFName());
}

/** The entity's OwnedEntities array property (its child entities), whose elements the override system records operations on. */
static const FProperty* GetOwnedEntitiesProperty()
{
	return verse::entity::StaticClass()->FindPropertyByName(verse::entity::GetOwnedEntitiesPropertyFName());
}

/**
 * Whether InOverriddenSet records an entity's array of objects (Components or OwnedEntities, whose node is InArrayNode) whole: the entity is
 * overridden whole at its root (root node Replace: what pasting an entity copied while overridden whole, or loading one saved so, restores),
 * or the array's own node is Replace. Loading then takes the array as saved (measured: Parity.EntityOverriddenWhole).
 *
 * Why the root first: the save asks the parent node first, and a Replace parent makes every property under it Replace, whatever the
 * property's own node says (FOverriddenPropertySet::GetOverriddenPropertyOperation).
 *
 * Example: Truck_1, an instance of P_Truck, is overridden whole at its root (pasted from a copy of an entity overridden whole). Then a
 * component Siren is added to Truck_1 in the editor, which gives the Components array a node of its own with the Add. Truck_1 is saved:
 * the save sees the Replace root and writes the array whole. If P_Truck later gains a component Horn, loading Truck_1 does not create it.
 * Asking the array's node alone would read a delta (an Add of Siren) and list Horn as inherited.
 */
static bool IsObjectArrayWhole(const FOverriddenPropertySet& InOverriddenSet, const FOverriddenPropertyNode* InArrayNode)
{
	return InOverriddenSet.GetRootOverriddenPropertyNode().GetOperation() == EOverriddenPropertyOperation::Replace || (InArrayNode != nullptr && InArrayNode->GetOperation() == EOverriddenPropertyOperation::Replace);
}

/**
 * Whether InEntity's save writes its array of objects InArrayProperty (Components or OwnedEntities) whole. Loading then takes the array as
 * saved: every element it lists is created, and an element the archetype gains later is not (measured: Parity.EntityOverriddenWhole).
 *
 * Results, by the entity's override set (FOverridableManager::GetOverriddenProperties):
 *   - a set: the set records the array whole (IsObjectArrayWhole: the root is Replace, whatever the array's node, or the array's node is Replace);
 *   - no set: the array differs from the archetype's, compared as the package save compares it.
 *
 * Why no set saves the array whole: the save runs the entity without overridable serialization (no set to enable it with,
 * UStruct::SerializeVersionedTaggedProperties). A property is then written when it is not Identical to the archetype's, with the save's
 * port flags (PPF_DeepCompareInstances | PPF_DeepCompareDSOsOnly). An array of subobjects is then written whole, every element
 * (FArrayProperty::SerializeItem, without an override set), and loading replaces the array with the saved elements.
 *
 * When the array is Identical to the archetype's: in practice only when both are empty. An element is a subobject of its own entity, never
 * the archetype's object. The two only compare deep when the element is a default subobject of its class (PPF_DeepCompareDSOsOnly), which
 * a component or a child entity is not. The array is then not written, and loading keeps the archetype's elements, those it gains later
 * included.
 *
 * Example: Truck_1, an instance of a prefab P_Truck with a mesh Body, without an override set (pasted from text without override
 * operations). Truck_1's save writes its Components array whole, [Body]. P_Truck later adds a Siren: Truck_1 loads without a Siren.
 */
static bool IsObjectArraySavedWhole(const verse::entity& InEntity, const FProperty* InArrayProperty)
{
	if (InArrayProperty == nullptr)
	{
		return false;
	}
	const FOverriddenPropertySet* OverriddenSet = FOverridableManager::Get().GetOverriddenProperties(&InEntity);
	if (OverriddenSet == nullptr)
	{
		const UObject* Archetype = InEntity.GetArchetype();
		return Archetype == nullptr || !InArrayProperty->Identical_InContainer(&InEntity, Archetype, /*ArrayIndex*/ 0, PPF_DeepCompareInstances | PPF_DeepCompareDSOsOnly);
	}
	return IsObjectArrayWhole(*OverriddenSet, OverriddenSet->GetOverriddenPropertyNode(FOverriddenPropertyNodeID(InArrayProperty)));
}

bool RecordLoadingRules::IsComponentDroppedOnLoad(const FTopLevelAssetPath& InClassPath)
{
	return !InClassPath.IsNull() && !FPackageName::DoesPackageExist(InClassPath.GetPackageName().ToString());
}

bool RecordLoadingRules::IsMissingClassReplacedByPlaceholder(const FTopLevelAssetPath& InClassPath)
{
	return UE::FPropertyBagRepository::IsPropertyBagPlaceholderObjectFeatureEnabled(UE::FPropertyBagRepository::EPlaceholderObjectFeature::ReplaceMissingTypeImportsOnLoad) && !FPackageName::IsScriptPackage(InClassPath.GetPackageName().ToString());
}

const UClass* RecordLoadingRules::GetComponentKeyClass(const UClass* InClass)
{
	if (InClass == nullptr || InClass->HasAnyClassFlags(CLASS_NewerVersionExists))
	{
		return nullptr;
	}
	// The cache is the game thread's, as every reader of entity metadata
	check(IsInGameThread());

	// Asked for every component of every composed record (one component per key type), so cached per class. The cache is dropped with the
	// generated structs, since a Verse rebuild replaces the classes; a class replaced since is rejected first, before the cache is looked at.
	struct FKeyClass
	{
		/** The key class ComputeKeyClass gave; null when it gave none (bHadKeyClass false). */
		TWeakObjectPtr<const UClass> KeyClass;

		/** Whether ComputeKeyClass gave a key class: a null KeyClass then means that class was destroyed since it was cached. */
		bool bHadKeyClass = false;
	};
	static TMap<TObjectKey<UClass>, FKeyClass> KeyClasses;
	static const FDelegateHandle InvalidatedHandle = Generated::Private::OnGeneratedStructsInvalidated().AddLambda([]()
	{
		KeyClasses.Reset();
	});

	if (const FKeyClass* Found = KeyClasses.Find(InClass))
	{
		if (!Found->bHadKeyClass)
		{
			return nullptr;
		}
		// A cached key class destroyed since is computed again:
		// - the cache reset waits while entity metadata is in use (InvalidateGeneratedStructs is deferred), and a garbage collection in
		//   that window can destroy a key class a rebuild replaced;
		// - a key class unloaded without being reinstanced drops no cache [unverified: no workflow found that unloads a Verse component
		//   class without reinstancing it].
		if (const UClass* KeyClass = Found->KeyClass.Get())
		{
			return KeyClass;
		}
	}
	const UClass* KeyClass = ComputeKeyClass(*InClass);
	KeyClasses.Add(InClass, FKeyClass
	{
		.KeyClass = KeyClass,
		.bHadKeyClass = KeyClass != nullptr,
	});
	return KeyClass;
}

bool RecordLoadingRules::PairsWithArchetype(FName InName, const UClass& InClass, FName InCandidateName, const UClass* InCandidateClass)
{
	if (InCandidateClass == nullptr || InCandidateName != InName)
	{
		return false;
	}
	return InCandidateClass->IsChildOf(&InClass);
}

bool RecordLoadingRules::IsReferenceInstancedFromArchetype(const UObject& InOwner, const FObjectProperty& InProperty, const UObject& InSubObject)
{
	const UObject* Archetype = InOwner.GetArchetype();
	const UStruct* PropertyOwner = InProperty.GetOwnerStruct();
	const UObject* Template = Archetype != nullptr && PropertyOwner != nullptr && Archetype->GetClass()->IsChildOf(PropertyOwner) ? InProperty.GetObjectPropertyValue_InContainer(Archetype) : nullptr;
	return Template != nullptr && InSubObject.GetArchetype() == Template;
}

bool RecordLoadingRules::KeepsValuesSavedFor(const TArray<FName>& InSavedForNameChain, const FSoftClassPath& InExportClass, const TArray<FName>& InResolvedNameChain)
{
	// One object per outer and name: another chain is another object, even under the same name
	if (InSavedForNameChain != InResolvedNameChain)
	{
		return false;
	}
	if (InExportClass.IsNull())
	{
		return true;
	}
	// An object an instance-only redirect removes is never created (GetExportClassPathOnLoad)
	const FExportClassOnLoad OnLoad = FindExportClassOnLoad(InExportClass.GetAssetPath());
	if (OnLoad.bRemovedOnLoad)
	{
		return false;
	}
	// A class a Verse rebuild replaced counts as no class (FindClassFollowingRedirects). So does a placeholder class in memory: an earlier load
	// created it for a class it could not find, which loading still cannot find, as ComposeEntityRecordLevel decides for a component's class.
	// The answer then does not depend on whether such a placeholder was created earlier in the session
	const bool bClassInMemory = OnLoad.Class != nullptr && !UE::FPropertyBagRepository::IsPropertyBagPlaceholderType(OnLoad.Class);
	return bClassInMemory || !IsComponentDroppedOnLoad(OnLoad.ClassPath);
}

bool RecordLoadingRules::KeepsExportSubObjectClass(const UClass* InExportClass, const UClass* InInheritedClass)
{
	return InExportClass != nullptr && InInheritedClass != nullptr && InExportClass != InInheritedClass;
}

Record::EInheritedSubObjectClasses RecordLoadingRules::GetInheritedSubObjectClasses(const FEntityMetaDataExportClasses& InExportClasses, FName InSavedComponentName, const UClass* InComponentClass, bool bInPrefabLevel)
{
	if (bInPrefabLevel || InComponentClass == nullptr)
	{
		return Record::EInheritedSubObjectClasses::FromParentLevel;
	}
	const FSoftClassPath* Saved = InExportClasses.FindComponentClass(InSavedComponentName);
	if (Saved == nullptr)
	{
		return Record::EInheritedSubObjectClasses::FromParentLevel;
	}
	const FExportClassOnLoad OnLoad = FindExportClassOnLoad(Saved->GetAssetPath());
	return !OnLoad.bRemovedOnLoad && OnLoad.Class == InComponentClass ? Record::EInheritedSubObjectClasses::KeepExportClass : Record::EInheritedSubObjectClasses::FromParentLevel;
}

bool RecordLoadingRules::IsElementListSavedWhole(EOverriddenPropertyOperation InArrayOperation)
{
	return InArrayOperation != EOverriddenPropertyOperation::None && InArrayOperation != EOverriddenPropertyOperation::SubObjectsShadowing;
}

bool RecordLoadingRules::IsElementInstanced(bool bInListed, bool bInHeldByLevel)
{
	return bInListed || bInHeldByLevel;
}

bool RecordLoadingRules::IsElementDefaultConstructedOnLoad(const FArrayProperty& InArray, bool bInReadWithoutDefaults)
{
	const FObjectProperty* Inner = CastField<FObjectProperty>(InArray.Inner);
	return bInReadWithoutDefaults && Inner != nullptr && Inner->HasAnyPropertyFlags(CPF_NonNullable) && Inner->PropertyClass != nullptr && !Inner->PropertyClass->HasAnyClassFlags(CLASS_Abstract) && UE::CoreUObject::Private::GetNonNullableBehavior() == UE::CoreUObject::Private::ENonNullableBehavior::CreateDefaultObjectIfPossible;
}

bool RecordLoadingRules::HasClassDefaultSubObject(const UClass& InClass, const FProperty& InField)
{
	const UObject* Defaults = InClass.GetDefaultObject(/*bCreateIfNeeded*/ false);
	if (Defaults == nullptr || InField.GetOwnerStruct() == nullptr || !InClass.IsChildOf(InField.GetOwnerStruct()))
	{
		return false;
	}
	if (const FArrayProperty* Array = CastField<FArrayProperty>(&InField))
	{
		const FObjectPropertyBase* Inner = CastField<FObjectPropertyBase>(Array->Inner);
		FScriptArrayHelper Elements(Array, Array->ContainerPtrToValuePtr<void>(Defaults));
		for (int32 Index = 0; Inner != nullptr && Index < Elements.Num(); ++Index)
		{
			const UObject* Element = Inner->GetObjectPropertyValue(Elements.GetRawPtr(Index));
			if (Element != nullptr && Element->IsIn(Defaults))
			{
				return true;
			}
		}
		return false;
	}
	const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(&InField);
	const UObject* Value = Object != nullptr ? Object->GetObjectPropertyValue_InContainer(Defaults) : nullptr;
	return Value != nullptr && Value->IsIn(Defaults);
}

void RecordLoadingRules::GetClassDefaultElements(const UClass& InClass, const FArrayProperty& InArray, TArray<FName>& OutNames)
{
	OutNames.Reset();
	const UObject* Defaults = InClass.GetDefaultObject(/*bCreateIfNeeded*/ false);
	const FObjectPropertyBase* Inner = CastField<FObjectPropertyBase>(InArray.Inner);
	if (Defaults == nullptr || Inner == nullptr || InArray.GetOwnerStruct() == nullptr || !InClass.IsChildOf(InArray.GetOwnerStruct()))
	{
		return;
	}
	FScriptArrayHelper Elements(&InArray, InArray.ContainerPtrToValuePtr<void>(Defaults));
	for (int32 Index = 0; Index < Elements.Num(); ++Index)
	{
		const UObject* Element = Inner->GetObjectPropertyValue(Elements.GetRawPtr(Index));
		if (Element != nullptr && Element->IsIn(Defaults))
		{
			OutNames.Add(Element->GetFName());
		}
	}
}

bool RecordLoadingRules::IsElementInheritedFromArchetype(const UObject& InOwner, const UObject& InElement)
{
	const UObject* OwnerArchetype = InOwner.GetArchetype();
	const UObject* ElementArchetype = InElement.GetArchetype();
	return OwnerArchetype != nullptr && ElementArchetype != nullptr && ElementArchetype->GetOuter() == OwnerArchetype;
}

const FEntityMetaDataRecordPath* RecordLoadingRules::ChooseObjectValuePath(TConstArrayView<FEntityMetaDataRecordPath> InPaths, const TMap<FEntityMetaDataRecordPath, EOverriddenPropertyOperation>& InOwnOperations)
{
	const FEntityMetaDataRecordPath* Held = InPaths.FindByPredicate([&InOwnOperations](const FEntityMetaDataRecordPath& Path) { const EOverriddenPropertyOperation* Operation = InOwnOperations.Find(Path); return Operation != nullptr && *Operation == EOverriddenPropertyOperation::Add; });
	return Held != nullptr ? Held : InPaths.FindByPredicate([&InOwnOperations](const FEntityMetaDataRecordPath& Path) { return InOwnOperations.Contains(Path); });
}

bool RecordLoadingRules::IsOneObjectOnLoad(FName InHeldName, const UClass& InHeldClass, FName InOtherName, const UClass* InOtherClass)
{
	return PairsWithArchetype(InHeldName, InHeldClass, InOtherName, InOtherClass);
}

const verse::component* RecordLoadingRules::FindArchetypeComponent(const verse::entity& InArchetype, const verse::component& InComponent)
{
	TArray<TNonNullPtr<verse::component>> Candidates;
	InArchetype.GetComponents(Candidates);
	for (TNonNullPtr<verse::component> Candidate : Candidates)
	{
		if (PairsWithArchetype(InComponent.GetFName(), *InComponent.GetClass(), Candidate->GetFName(), Candidate->GetClass()))
		{
			return Candidate.Get();
		}
	}
	return nullptr;
}

bool RecordLoadingRules::IsArchetypeOfSubclass(const FEntityMetaDataComposedComponent& InInherited, const UClass& InClass)
{
	return InInherited.Class != nullptr && InInherited.Class != &InClass && InInherited.Class->IsChildOf(&InClass);
}

bool RecordLoadingRules::IsOwnedEntitiesArrayOverriddenWhole(const verse::entity& InEntity)
{
	return IsObjectArraySavedWhole(InEntity, GetOwnedEntitiesProperty());
}

bool RecordLoadingRules::IsComponentsArrayOverriddenWhole(const verse::entity& InEntity)
{
	return IsObjectArraySavedWhole(InEntity, GetComponentsProperty());
}

TSet<FName> RecordLoadingRules::GetComponentsAddedByOverrides(const verse::entity& InEntity)
{
	TSet<FName> Added;
	const FProperty* ComponentsProperty = GetComponentsProperty();
	if (IsObjectArraySavedWhole(InEntity, ComponentsProperty))
	{
		// The array is saved whole: loading creates every element of it, whatever the archetype has
		TArray<TNonNullPtr<verse::component>> Components;
		InEntity.GetComponents(Components);
		for (TNonNullPtr<verse::component> Component : Components)
		{
			Added.Add(Component->GetFName());
		}
		return Added;
	}
	// Not saved whole: only an entity with an override set writes elements one by one (IsObjectArraySavedWhole)
	const FOverriddenPropertySet* OverriddenSet = FOverridableManager::Get().GetOverriddenProperties(&InEntity);
	const FOverriddenPropertyNode* ArrayNode = OverriddenSet != nullptr && ComponentsProperty != nullptr ? OverriddenSet->GetOverriddenPropertyNode(FOverriddenPropertyNodeID(ComponentsProperty)) : nullptr;
	if (ArrayNode == nullptr)
	{
		return Added;
	}
	// An element's node is identified by its object, and a node ID's object is not readable: each component of InEntity is looked up by
	// the ID made from it, as the override system makes the element IDs (FOverriddenPropertyNodeID::FromArrayElement)
	TArray<TNonNullPtr<verse::component>> Components;
	InEntity.GetComponents(Components);
	for (TNonNullPtr<verse::component> Component : Components)
	{
		const FOverriddenPropertyNode* ElementNode = ArrayNode->FindNode(FOverriddenPropertyNodeID(Component.Get()));
		if (ElementNode != nullptr && ElementNode->GetOperation() == EOverriddenPropertyOperation::Add)
		{
			Added.Add(Component->GetFName());
		}
	}
	return Added;
}

void RecordLoadingRules::GetComponentsRemovedByOverrides(const verse::entity& InEntity, TSet<FName>& OutRemoved, bool& bOutArraySavedWhole)
{
	OutRemoved.Reset();
	bOutArraySavedWhole = false;
	const FProperty* ComponentsProperty = GetComponentsProperty();
	if (IsObjectArraySavedWhole(InEntity, ComponentsProperty))
	{
		bOutArraySavedWhole = true;
		return;
	}
	// Not saved whole: only an entity with an override set writes removals (IsObjectArraySavedWhole)
	const FOverriddenPropertySet* OverriddenSet = FOverridableManager::Get().GetOverriddenProperties(&InEntity);
	const FOverriddenPropertyNode* ArrayNode = OverriddenSet != nullptr && ComponentsProperty != nullptr ? OverriddenSet->GetOverriddenPropertyNode(FOverriddenPropertyNodeID(ComponentsProperty)) : nullptr;
	if (ArrayNode == nullptr)
	{
		// The array as the archetype has it: nothing removed
		return;
	}
	// A removed element's node is identified by the archetype's component it removes, and a node ID's object is not readable: each
	// component of InEntity's archetype is looked up by the ID made from it
	const verse::entity* Archetype = Cast<verse::entity>(InEntity.GetArchetype());
	if (Archetype == nullptr)
	{
		return;
	}
	TArray<TNonNullPtr<verse::component>> TemplateComponents;
	Archetype->GetComponents(TemplateComponents);
	for (TNonNullPtr<verse::component> TemplateComponent : TemplateComponents)
	{
		const FOverriddenPropertyNode* ElementNode = ArrayNode->FindNode(FOverriddenPropertyNodeID(TemplateComponent.Get()));
		if (ElementNode != nullptr && ElementNode->GetOperation() == EOverriddenPropertyOperation::Remove)
		{
			OutRemoved.Add(TemplateComponent->GetFName());
		}
	}
}

RecordLoadingRules::EComponentClassConflict RecordLoadingRules::DecideComponentClassConflict(const FEntityMetaDataComposedComponent* InInheritedComponent, const UClass& InClass, EOverriddenPropertyOperation InOperation, bool bInListedAsReplacingInherited, bool bInPrefabLevel)
{
	if (InInheritedComponent != nullptr && IsArchetypeOfSubclass(*InInheritedComponent, InClass) && !(InOperation == EOverriddenPropertyOperation::Add && bInListedAsReplacingInherited))
	{
		// The inherited component, of a subclass of this level's component class, is the archetype of this level's component: read over
		// the inherited component in this level's class, on an instance as on a prefab level (measured: the level's class stays)
		return EComponentClassConflict::ReadOverSubclass;
	}
	if (InInheritedComponent == nullptr || InInheritedComponent->Class == &InClass)
	{
		return EComponentClassConflict::None;
	}
	if (InOperation == EOverriddenPropertyOperation::Modified)
	{
		// The inherited class changed since this level was saved: loading takes the inherited component of the new class. An instance's
		// values of the old class are dropped; a prefab level's values are read over the inherited component, by name (measured).
		return !bInPrefabLevel || InInheritedComponent->Class == nullptr ? EComponentClassConflict::LeaveOut : EComponentClassConflict::ReadAsInheritedClass;
	}
	if (!bInListedAsReplacingInherited)
	{
		// This level added the component under a name that the inherited level has gained since
		if (bInPrefabLevel)
		{
			bool bLeaveOut = InInheritedComponent->Class == nullptr;
			return bLeaveOut ? EComponentClassConflict::LeaveOut : EComponentClassConflict::ReadAsInheritedClass;
		}
		return EComponentClassConflict::Rename;
	}
	return EComponentClassConflict::ReplaceInPlace;
}

FName RecordLoadingRules::MakeFreeComponentName(FName InName, const TMap<FName, FEntityMetaDataComposedComponent>& InComposed, const TMap<FName, FEntityMetaDataSavedComponentLevel>& InEntries)
{
	// An FName's number is its suffix plus one: 1 is _0. Only the entity's components are checked: a child entity or another object of the
	// same outer holding the candidate name is unknown here, and loading would then pick another name; not modeled, as no editor-made
	// content has a child entity named after a component class (KEB_ComponentNamesAreClassAndIndex: entities get a unique suffix)
	FName Candidate(InName, 1);
	while (Candidate == InName || InComposed.Contains(Candidate) || InEntries.Contains(Candidate))
	{
		Candidate.SetNumber(Candidate.GetNumber() + 1);
	}
	return Candidate;
}

void RecordLoadingRules::PlaceInComponentOrder(FName InName, bool bInLoadedOverInherited, TArray<FName>& InOutOrder)
{
	if (!bInLoadedOverInherited)
	{
		InOutOrder.Remove(InName);
	}
	InOutOrder.AddUnique(InName);
}

void RecordLoadingRules::KeepOneComponentPerKeyType(TArray<FName>& InOutOrder, TMap<FName, FEntityMetaDataComposedComponent>& InOutComponents, TMap<FName, FEntityMetaDataComposedComponent>& OutShadowed)
{
	TSet<const UClass*> KeptKeys;
	for (int32 Index = InOutOrder.Num() - 1; Index >= 0; --Index)
	{
		const FName Name = InOutOrder[Index];
		FEntityMetaDataComposedComponent* Component = InOutComponents.Find(Name);
		if (Component == nullptr)
		{
			InOutOrder.RemoveAt(Index);
			continue;
		}
		const UClass* KeyClass = GetComponentKeyClass(Component->Class);
		bool bKeyKept = false;
		if (KeyClass != nullptr)
		{
			KeptKeys.Add(KeyClass, &bKeyKept);
		}
		if (bKeyKept)
		{
			OutShadowed.Add(Name, MoveTemp(*Component));
			InOutComponents.Remove(Name);
		}
	}
}

FString RecordLoadingRules::RedirectClassPath(const FString& InClassPath)
{
	const FCoreRedirectObjectName OldName(InClassPath);
	const FCoreRedirectObjectName NewName = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Class, OldName);
	return NewName != OldName ? NewName.ToString() : InClassPath;
}

/**
 * The top-level asset path InName names; null, with a log, when it names an object inside another (an outer set): a class redirect leading
 * there names no class a top-level path can find.
 */
static FTopLevelAssetPath ToTopLevelAssetPath(const FCoreRedirectObjectName& InName, const FTopLevelAssetPath& InFrom)
{
	if (!InName.OuterName.IsNone())
	{
		UE_LOGF(LogEntity, Log, "Entity metadata: a class redirect leads '%ls' to '%ls', inside another object: refused, no class there.", *InFrom.ToString(), *InName.ToString());
		return FTopLevelAssetPath();
	}
	return FTopLevelAssetPath(InName.PackageName, InName.ObjectName);
}

FTopLevelAssetPath RecordLoadingRules::RedirectClassPath(const FTopLevelAssetPath& InClassPath)
{
	if (InClassPath.IsNull())
	{
		return InClassPath;
	}
	// Asked with the path's own two names: no name of the whole path is made
	const FCoreRedirectObjectName OldName(InClassPath);
	const FCoreRedirectObjectName NewName = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Class, OldName);
	return NewName != OldName ? ToTopLevelAssetPath(NewName, InClassPath) : InClassPath;
}

FTopLevelAssetPath RecordLoadingRules::GetExportClassPathOnLoad(const FTopLevelAssetPath& InClassPath, bool& bOutDropped)
{
	bOutDropped = false;
	if (InClassPath.IsNull())
	{
		return InClassPath;
	}
	// The class the export has once its import is redirected, then the instance-only redirects on it, as FixupExportMap looks them up
	// A refused redirect (leading inside another object) leaves the saved path, where FindClassFollowingRedirects finds no class either
	const FTopLevelAssetPath Redirect = RecordLoadingRules::RedirectClassPath(InClassPath);
	const FTopLevelAssetPath RedirectedPath = Redirect.IsNull() ? InClassPath : Redirect;
	const FCoreRedirectObjectName Redirected(RedirectedPath);
	const ECoreRedirectFlags InstanceOnly = ECoreRedirectFlags::Type_Class | ECoreRedirectFlags::Category_InstanceOnly;
	if (FCoreRedirects::IsKnownMissing(InstanceOnly, Redirected))
	{
		bOutDropped = true;
		return FTopLevelAssetPath();
	}
	const FCoreRedirectObjectName Instance = FCoreRedirects::GetRedirectedName(InstanceOnly, Redirected);
	return Instance != Redirected ? ToTopLevelAssetPath(Instance, RedirectedPath) : InClassPath;
}

RecordLoadingRules::FExportClassOnLoad RecordLoadingRules::FindExportClassOnLoad(const FTopLevelAssetPath& InSavedClassPath)
{
	FExportClassOnLoad Result;
	const FTopLevelAssetPath OnLoadClassPath = GetExportClassPathOnLoad(InSavedClassPath, Result.bRemovedOnLoad);
	// Loading never creates an object whose class an instance-only redirect removes: no class to look for
	if (!Result.bRemovedOnLoad)
	{
		Result.Class = Generated::FindClassFollowingRedirects(OnLoadClassPath, Result.ClassPath);
	}
	return Result;
}

bool RecordLoadingRules::IsExportRenamedOnLoad(const FTopLevelAssetPath& InClassPath, FName InObjectName)
{
	FName NewName;
	return FindExportRenameOnLoad(InClassPath, InObjectName, NewName);
}

bool RecordLoadingRules::FindExportRenameOnLoad(const FTopLevelAssetPath& InClassPath, FName InObjectName, FName& OutNewName)
{
	OutNewName = NAME_None;
	if (InClassPath.IsNull() || InObjectName.IsNone())
	{
		return false;
	}
	const FString SavedClassPath = InClassPath.ToString();
	const FString ObjectName = InObjectName.ToString();
	// Two class paths are looked up: the value changes can be listed under the saved class path, or under the class path its class
	// redirects lead to
	for (const FString& Path : { SavedClassPath, RecordLoadingRules::RedirectClassPath(SavedClassPath) })
	{
		// The map holds old object name -> new object name (Valet_BasicTruck_Monster_Proto_0 -> emr_body)
		const TMap<FString, FString>* RenamesByOldName = FCoreRedirects::GetValueRedirects(ECoreRedirectFlags::Type_Class, FCoreRedirectObjectName(Path));
		if (const FString* NewName = RenamesByOldName != nullptr ? RenamesByOldName->Find(ObjectName) : nullptr)
		{
			// An empty new name removes the export on load (LinkerLoad.cpp FixupExportMap)
			OutNewName = NewName->IsEmpty() ? NAME_None : FName(**NewName);
			return true;
		}
	}
	return false;
}

bool RecordLoadingRules::IsSaved(const FPackageStructuredMetadataContext& InSaveContext, const UObject& InObject)
{
	// The save's one query answers both cases: the package's own objects by the save's final export set, another package's (a prefab's
	// template objects) by SavePackage's saveable test, computed by the save in progress
	return InSaveContext.IsSaved(&InObject);
}

bool RecordLoadingRules::SavesOwnedEntityRemovals(const verse::entity& InEntity)
{
	// Whether the entity saves its owned entities in their own packages (UBaseEntity::GetSaveOwnedEntitiesAsExternalFiles, which is
	// RF_HasDynamicImports || bSaveOwnedEntitiesAsExternalFiles). At save time that is the same answer as RF_HasDynamicImports alone, the flag
	// loading reads: entity::PreSave, which the save routes to the entity before it harvests this hook, sets bSaveOwnedEntitiesAsExternalFiles
	// to RF_HasDynamicImports when the two differ (with an ensure), and nothing changes either one in between
	return !InEntity.GetSaveOwnedEntitiesAsExternalFiles();
}

// @todo_sg_metadata Per-subobject-class record rules are to replace this verse::material branch, so that the generic record code
// names no subobject class.
void RecordLoadingRules::ApplyMaterialPathFallback(Record::FComponentLevel& InOutComponentLevel)
{
	const FEntityMetaDataComponentHeader* Header = InOutComponentLevel.Header.GetPtrOrNull();
	const UScriptStruct* PayloadStruct = InOutComponentLevel.Payload.GetScriptStruct();
	if (Header == nullptr || PayloadStruct == nullptr)
	{
		return;
	}
	for (const TPair<FEntityMetaDataRecordPath, FEntityMetaDataSavedComponentSubObjectEntry>& Pair : Header->SubObjects)
	{
		const UClass* Class = Header->FindSubObjectClass(Pair.Key);
		if (Class == nullptr || !Class->IsChildOf(verse::material::StaticClass()))
		{
			continue;
		}
		// The empty path names no payload field: no material wrapper value to fill
		if (Pair.Key.IsEmpty())
		{
			continue;
		}
		// The material wrapper's value in the payload: a struct field named after each whole segment of the wrapper's subobject property path
		const UScriptStruct* Type = nullptr;
		void* Value = const_cast<void*>(Record::Private::FindValueAtPath(*PayloadStruct, InOutComponentLevel.Payload.GetMutableMemory(), Pair.Key, Type));
		if (Type == nullptr || Value == nullptr || !Record::GetAssetPathValue(*Type, Value).IsNull())
		{
			continue;
		}
		const FSoftObjectPath Fallback = GetMaterialPathFallback(*Class->GetDefaultObject());
		if (!Fallback.IsNull())
		{
			Record::SetAssetPathValue(*Type, Fallback, Value);
		}
	}
}

FSoftObjectPath RecordLoadingRules::GetMaterialPathFallback(const UObject& InObject)
{
	if (const verse::material* Material = Cast<verse::material>(&InObject))
	{
		const FString MaterialPath = VerseStringToFString(Material->MaterialPath.Get());
		if (!MaterialPath.IsEmpty())
		{
			return FSoftObjectPath(MaterialPath);
		}
	}
	return FSoftObjectPath();
}

} // namespace UE::EntityMetaData

#endif // WITH_EDITORONLY_DATA
