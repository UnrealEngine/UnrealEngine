// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LoadingRules/EntityMetaDataHierarchyLoadingRules.h"

#include "EntityClassMetaData.h"
#include "EntityMetaDataPackageScan.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "MetaData/LoadingRules/EntityMetaDataRecordLoadingRulesInternal.h"
#include "Misc/PackageName.h"
#include "Misc/StringBuilder.h"
#include "UObject/Class.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UObjectGlobals.h"

namespace UE::EntityMetaData
{

/**
 * The object path of a template entity: the entity at InTemplateEntity.TemplateEntityPath in the template of the prefab
 * InTemplateEntity.PrefabMetaData.
 *
 * Results:
 *   - the prefab's class default object for an empty path;
 *   - unset without a prefab.
 *
 * Example: a prefab P_Truck saved in /Game/P_Truck (class P_Truck_C) whose root has a template child Cab:
 *   - P_Truck with an empty path (the root itself): /Game/P_Truck.Default__P_Truck_C;
 *   - P_Truck with [Cab]: /Game/P_Truck.Default__P_Truck_C:Cab.
 */
static FSoftObjectPath MakeTemplateEntityObjectPath(const Compose::Private::FPrefabLevelPath& InTemplateEntity)
{
	const FEntityClassMetaData* Class = InTemplateEntity.PrefabMetaData;
	if (Class == nullptr)
	{
		return FSoftObjectPath();
	}
	TStringBuilder<256> SubPath;
	for (const FName Name : InTemplateEntity.TemplateEntityPath)
	{
		if (SubPath.Len() > 0)
		{
			SubPath << TEXT('.');
		}
		SubPath << Name;
	}
	FTopLevelAssetPath DefaultObject(Class->ClassPath.GetPackageName(), FName(*(FString(DEFAULT_OBJECT_PREFIX) + Class->ClassPath.GetAssetName().ToString())));
	return FSoftObjectPath(DefaultObject, FString(SubPath.ToView()));
}

/**
 * Whether InClass's default object has a template entity at InTemplateEntityPath: InClass's own template has one, or a class of its parent
 * chain does (loading builds the default object from the parent classes, see IsTemplateEntityInherited).
 *
 * Example: Garage_1, an instance of a prefab P_Garage in a map, holds Truck_X, an instance of a prefab P_Truck that the map added. No class
 * of P_Garage's chain has Truck_X, so the answer for [Truck_X] is false: Truck_X's archetype is P_Truck's default object, not an entity
 * under P_Garage's.
 *
 * Matched by names only, while loading also asks the class (CanInheritedEntityBeArchetype): a template entity of the same full name and of a
 * class that does not pair is taken as the counterpart. Only hand-made internal names reach it (the editor keeps the unique suffix), and
 * loading then renames the instance's entity away, which the metadata does not represent either (see SelectInheritedRecord).
 * @todo_sg_metadata ask the class too once a same-name entity of another class is represented
 */
static bool HasTemplateEntityInClassChain(const FEntityClassMetaData* InClass, FTemplateEntityPathView InTemplateEntityPath, UEntityClassMetaData* InClassMetaData)
{
	if (UE::EntityMetaData::HierarchyLoadingRules::FindTemplateEntity(InClass->Templates, InTemplateEntityPath).IsSet())
	{
		return true;
	}
	if (InClassMetaData == nullptr || InClass->ParentClassPath.IsNull())
	{
		return false;
	}
	bool bFound = false;
	InClassMetaData->WalkClassChain(InClass->ParentClassPath, [InTemplateEntityPath, &bFound](const FTopLevelAssetPath& Path, const FEntityClassMetaData* Ancestor)
	{
		bFound = Ancestor != nullptr && UE::EntityMetaData::HierarchyLoadingRules::FindTemplateEntity(Ancestor->Templates, InTemplateEntityPath).IsSet();
		return !bFound;
	});
	return bFound;
}

/**
 * Whether the prefab InClass got the template entity at InTemplateEntityPath from its parent prefab, rather than placing the entity itself.
 *
 * True when the parent prefab, or any prefab the parent derives from, has a template entity at the same names. False for the prefab's
 * root (an empty path) and for a prefab with no parent prefab.
 *
 * Every prefab of the parent chain is asked, not only the parent, because the parent's file can be out of date. Loading builds a prefab's
 * default object from its parent's default object in memory, which has everything the parent inherited, even an entity added to the
 * parent's own parent after the parent was last saved.
 *
 * Example, with three prefabs: P_Truck, P_TruckLite derived from P_Truck, and P_TruckLong derived from P_TruckLite.
 *   - P_TruckLite is saved. Then P_Truck gains a child entity Trailer and is saved. P_TruckLite is not saved again.
 *   - P_TruckLite's file has no Trailer, but once loaded P_TruckLite has one, and so does P_TruckLong.
 *   - Asked for P_TruckLong and [Trailer]: true (P_TruckLite's file has no Trailer, P_Truck's file has one).
 */
static bool IsTemplateEntityInherited(const FEntityClassMetaData& InClass, FTemplateEntityPathView InTemplateEntityPath, UEntityClassMetaData* InClassMetaData)
{
	if (InTemplateEntityPath.IsEmpty() || InClassMetaData == nullptr)
	{
		return false;
	}
	const FEntityClassMetaData* ParentClass = InClassMetaData->FindOrLoad(InClass.ParentClassPath);
	// @todo_sg_metadata stop at a class that removed the entity, once a removal between the entity and the class that placed it is represented
	return ParentClass != nullptr && HasTemplateEntityInClassChain(ParentClass, InTemplateEntityPath, InClassMetaData);
}

/**
 * The template entity that is an entity's archetype: the prefab that holds it and its path in that prefab's template.
 *
 * Results:
 *   - the entity's counterpart in the prefab of the outermost prefab instance root around the entity whose prefab has one
 *     (UObjectArchetype.cpp: an entity's archetype is the entity of the same name under its outer's archetype, otherwise the class default
 *     object). A nested instance an enclosing instance's own level added has no counterpart in the enclosing prefab: the next prefab's is
 *     taken;
 *   - no prefab (a null PrefabMetaData) when no prefab around the entity has metadata: the archetype is then no template entity (loading
 *     takes the class default object).
 *
 * In a prefab's own template store, that prefab's default object is never the archetype, because the entity is under it.
 *   - The prefab's root and an entity the prefab inherited take the parent prefab's counterpart.
 *   - An entity the prefab placed itself takes the counterpart in the next prefab of InEntityChain.LevelPaths (the prefab of the nested instance
 *     that holds the entity in the prefab's template).
 *
 * Example, with a prefab P_Truck, a prefab P_Garage whose template holds GarageTruck, an instance of P_Truck, and a prefab P_GarageLarge
 * derived from P_Garage:
 *   - Truck_1, an instance of P_Truck placed in a map: P_Truck with an empty path (P_Truck's root);
 *   - GarageTruck under Garage_1, an instance of P_Garage placed in a map: P_Garage with [GarageTruck];
 *   - Truck_X, an instance of P_Truck that the map added under Garage_1: P_Truck with an empty path (P_Garage has no Truck_X);
 *   - GarageTruck in P_GarageLarge's template store: P_Garage with [GarageTruck] (P_GarageLarge inherited GarageTruck from P_Garage, so
 *     P_Garage's template, not P_GarageLarge's).
 */
static Compose::Private::FPrefabLevelPath FindArchetypeTemplateEntity(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData)
{
	for (int32 PathIndex = 0; PathIndex < InEntityChain.LevelPaths.Num(); ++PathIndex)
	{
		const Compose::Private::FPrefabLevelPath& TemplatePath = InEntityChain.LevelPaths[PathIndex];
		if (TemplatePath.PrefabMetaData == nullptr)
		{
			continue;
		}
		if (&TemplatePath.PrefabMetaData->Templates != &InEntityChain.GetStore())
		{
			// A nested instance that this level's prefab has no counterpart for (an enclosing instance's own level added it): the archetype
			// is in the next level's prefab
			if (!HasTemplateEntityInClassChain(TemplatePath.PrefabMetaData, TemplatePath.TemplateEntityPath, InClassMetaData))
			{
				continue;
			}
			return TemplatePath;
		}
		// The store's own prefab as the last level (the entity is its root, or is outside every nested prefab instance): there is no next
		// level to take the archetype from, so the parent prefab's counterpart is taken. Without a parent class that has prefab metadata (the
		// prefab derives from no prefab, or the parent prefab cannot be read), no template entity is the archetype
		// @todo_sg_metadata return no path for an entity the prefab placed itself: the parent prefab has no counterpart, and this path names nothing
		const bool bIsLastLevel = PathIndex == InEntityChain.LevelPaths.Num() - 1;
		if (bIsLastLevel)
		{
			const FEntityClassMetaData* ParentClass = InClassMetaData != nullptr ? InClassMetaData->FindOrLoad(TemplatePath.PrefabMetaData->ParentClassPath) : nullptr;
			return ParentClass != nullptr ? Compose::Private::FPrefabLevelPath{ ParentClass, TemplatePath.TemplateEntityPath } : Compose::Private::FPrefabLevelPath();
		}
		// The store's own prefab: an entity the prefab inherited has the parent prefab's counterpart as archetype (instanced from that entity
		// when the prefab's class default object is built); an entity the prefab placed itself has the next level's
		if (IsTemplateEntityInherited(*TemplatePath.PrefabMetaData, TemplatePath.TemplateEntityPath, InClassMetaData))
		{
			const FEntityClassMetaData* ParentClass = InClassMetaData->FindOrLoad(TemplatePath.PrefabMetaData->ParentClassPath);
			return { ParentClass, TemplatePath.TemplateEntityPath };
		}
	}
	return Compose::Private::FPrefabLevelPath();
}

/**
 * Whether the class at InClassPath is the class at InBaseClassPath or derives from it, as UClass::IsChildOf answers for classes in memory.
 * A prefab class that is not in memory is followed along the parent chain the class metadata read, through the redirector a renamed or
 * moved prefab left. Loads nothing.
 */
static bool IsClassChildOf(const FTopLevelAssetPath& InClassPath, const FTopLevelAssetPath& InBaseClassPath, UEntityClassMetaData* InClassMetaData)
{
	// The same path names the same class
	if (InClassPath == InBaseClassPath)
	{
		return true;
	}
	if (InClassPath.IsNull() || InBaseClassPath.IsNull())
	{
		return false;
	}
	// The base class as loading resolves it: a prefab renamed or moved leaves a redirector under the old path, which loading follows
	// to the class's new path (FindOrLoad follows it too)
	const FEntityClassMetaData* BasePrefab = InClassMetaData != nullptr ? InClassMetaData->FindOrLoad(InBaseClassPath) : nullptr;
	const FTopLevelAssetPath BaseClassPath = BasePrefab != nullptr ? BasePrefab->ClassPath : InBaseClassPath;
	const UClass* BaseInMemory = FindObject<UClass>(BaseClassPath);
	TSet<FTopLevelAssetPath> Visited;
	FTopLevelAssetPath Current = InClassPath;
	while (!Current.IsNull() && !Visited.Contains(Current))
	{
		Visited.Add(Current);
		if (Current == BaseClassPath)
		{
			return true;
		}
		// A class in memory has its whole parent chain in memory: the classes answer
		if (const UClass* InMemory = FindObject<UClass>(Current))
		{
			return BaseInMemory != nullptr && InMemory->IsChildOf(BaseInMemory);
		}
		const FEntityClassMetaData* Class = InClassMetaData != nullptr ? InClassMetaData->FindOrLoad(Current) : nullptr;
		if (Class == nullptr)
		{
			return false;
		}
		// A path a renamed or moved prefab left a redirector under: FindOrLoad followed it, as loading does, so the class's new path is asked next
		Current = Class->ClassPath != Current ? Class->ClassPath : Class->ParentClassPath;
	}
	return false;
}

HierarchyLoadingRules::EClassLoadResult HierarchyLoadingRules::DecideClassLoadResult(const FTopLevelAssetPath& InClassPath, UEntityClassMetaData& InClassMetaData)
{
	// The class at the path, when in memory, is the class loading resolves a class import to. A path a renamed or moved prefab left a
	// redirector under does not count the class the redirector leads to: loading opens that class's file to follow the redirector, even
	// with the class in memory, so a class whose new file is gone is missing. A placeholder class in memory is not the class: an earlier
	// load created it in place of a class it could not find, and a load now still cannot find the real one, so it counts as not in memory
	const auto IsInMemory = [](const FTopLevelAssetPath& Path)
	{
		const UClass* InMemory = FindObject<UClass>(Path);
		return InMemory != nullptr && !UE::FPropertyBagRepository::IsPropertyBagPlaceholderType(InMemory);
	};
	if (IsInMemory(InClassPath))
	{
		return EClassLoadResult::Found;
	}

	// Whether a class that is not in memory has a readable package holding it, from which loading loads it
	const auto IsOnDisk = [&InClassMetaData](const FTopLevelAssetPath& Path)
	{
		bool bOnDisk = false;
		switch (InClassMetaData.GetPackageState(Path))
		{
		case EEntityClassPackageState::WithMetaData:
		case EEntityClassPackageState::WithoutMetaData:
		case EEntityClassPackageState::CookedForEditor:
		case EEntityClassPackageState::ParentChainCycle:
			// A readable prefab package holding the class: loading loads it from there, with or without metadata, cooked or not (a parent
			// cycle crashes the load rather than failing the import)
			bOnDisk = true;
			break;
		case EEntityClassPackageState::NoPackageFile:
			// No file to load the class from: a native or Verse class that is not in memory (deleted), or a prefab whose file is gone
		case EEntityClassPackageState::Unreadable:
			// The file cannot be read, so the class import fails as if it were gone
		case EEntityClassPackageState::NoClassDefaultObject:
			// The file holds no class: the import fails
			bOnDisk = false;
			break;
		}
		return bOnDisk;
	};
	bool bFoundOnDisk = IsOnDisk(InClassPath);

	// A prefab class loads only with its parent class: loading fails a class whose parent it cannot find ("Failed to load ... as Parent
	// for ... - both will fail to load", FLinkerLoad::CreateExport), as if the class's own package were gone. The parent chain as the
	// packages name it decides, up to a class in memory or one with no readable package. A class cooked for editor has no metadata, so the
	// chain stops at it (WalkClassChain), but loading needs its parent class all the same: the walk goes on from that parent
	// (UEntityClassMetaData::GetCookedForEditorParentClass)
	FTopLevelAssetPath WalkFrom = bFoundOnDisk ? InClassPath : FTopLevelAssetPath();
	TSet<FTopLevelAssetPath, DefaultKeyFuncs<FTopLevelAssetPath>, TInlineSetAllocator<4>> WalkedFrom;
	while (!WalkFrom.IsNull() && bFoundOnDisk)
	{
		bool bAlreadyWalked = false;
		WalkedFrom.Add(WalkFrom, &bAlreadyWalked);
		if (bAlreadyWalked)
		{
			break;
		}
		const FTopLevelAssetPath Start = WalkFrom;
		WalkFrom = FTopLevelAssetPath();
		InClassMetaData.WalkClassChain(Start, [&InClassPath, &InClassMetaData, &Start, &WalkFrom, &IsOnDisk, &IsInMemory, &bFoundOnDisk](const FTopLevelAssetPath& Path, const FEntityClassMetaData* Class)
		{
			// The class asked about is on disk (checked above); every other class, the parent a walk goes on from included, is a parent class
			const bool bAskedClass = Start == InClassPath && (Path == InClassPath || (Class != nullptr && Class->ClassPath == InClassPath));
			if (!bAskedClass)
			{
				if (IsInMemory(Path))
				{
					return false;
				}
				if (!IsOnDisk(Path))
				{
					bFoundOnDisk = false;
					return false;
				}
			}
			if (Class == nullptr)
			{
				WalkFrom = InClassMetaData.GetCookedForEditorParentClass(Path);
			}
			return Class != nullptr;
		});
	}
	if (bFoundOnDisk)
	{
		return EClassLoadResult::Found;
	}

	// Loading creates a placeholder class instead of failing only when the engine's instance data object placeholders are enabled with
	// their feature that replaces missing type imports (IDO.Placeholder.Feature.ReplaceMissingTypeImportsOnLoad, on by default;
	// FLinkerLoad::TryCreatePlaceholderClassImport), and never for a native class (a /Script package):
	// RecordLoadingRules::IsMissingClassReplacedByPlaceholder, the answer for a component's class too
	const bool bPlaceholder = RecordLoadingRules::IsMissingClassReplacedByPlaceholder(InClassPath);
	return bPlaceholder ? EClassLoadResult::Placeholder : EClassLoadResult::Missing;
}

HierarchyLoadingRules::EEntityCreatedOnLoad HierarchyLoadingRules::DoesLoadingCreateChildEntity(const FChildEntityCreationFacts& InFacts, TFunctionRef<bool()> InIsAddedAtItsOwnLevel)
{
	if (InFacts.bParentEntityHasPlaceholderClass)
	{
		// A placeholder class has no template: the child is created only when the child's own level added it, which an unreadable record
		// of the child cannot say
		if (InFacts.bChildEntityRecordUnreadable)
		{
			return EEntityCreatedOnLoad::Unknown;
		}
		return InIsAddedAtItsOwnLevel() ? EEntityCreatedOnLoad::Created : EEntityCreatedOnLoad::NotCreated;
	}
	if (InFacts.bParentEntityOwnedEntitiesWhole)
	{
		// Loading takes the parent's array of owned entities as saved: every child it saved
		return EEntityCreatedOnLoad::Created;
	}
	if (!InFacts.bParentEntityHasPrefabLevels)
	{
		// No prefab level for the parent in metadata (it inherits from nothing): every child is authored where it is saved.
		return EEntityCreatedOnLoad::Created;
	}
	if (InFacts.NearestTemplateChildIssues != nullptr && !InFacts.bNearerLevelUnreadable)
	{
		// The nearest template child of the same name is the child's archetype, unless the template child's own prefab level does not create
		// the template child either (the template child's own template child is gone since: KEB_InheritedChildNeedsTemplateChild at prefab
		// level, or the template child's class is missing)
		EIssue NotCreated = EIssue::ClassMissing | EIssue::TemplateChildMissing;
		if (!EnumHasAnyFlags(*InFacts.NearestTemplateChildIssues, NotCreated))
		{
			return EEntityCreatedOnLoad::Created;
		}
	}

	// The child's own record: where the entity was created is its own level's fact.
	if (!InFacts.bChildEntityRecordUnreadable && InIsAddedAtItsOwnLevel())
	{
		return EEntityCreatedOnLoad::Created;
	}
	// No known fact creates the child. One that could is unknown: the parent's owned entities array may be whole, the child's own level
	// may have added it, or a level nearer than the one that answered (or than none) may hold it
	if (InFacts.bParentEntityRecordUnreadable || InFacts.bChildEntityRecordUnreadable || InFacts.bNearerLevelUnreadable)
	{
		return EEntityCreatedOnLoad::Unknown;
	}
	return EEntityCreatedOnLoad::NotCreated;
}

bool HierarchyLoadingRules::CanInheritedEntityBeArchetype(const FTopLevelAssetPath& InInheritedEntityClassPath, const FTopLevelAssetPath& InEntityClassPath, UEntityClassMetaData* InClassMetaData)
{
	return IsClassChildOf(InInheritedEntityClassPath, InEntityClassPath, InClassMetaData);
}

FSoftObjectPath HierarchyLoadingRules::GetInheritedChildArchetypePath(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, FName InChildName, UEntityClassMetaData* InClassMetaData)
{
	// The child's archetype is the entity of the child's name under the parent's archetype; no path when the parent's archetype is no template entity
	Compose::Private::FPrefabLevelPath ChildArchetype = FindArchetypeTemplateEntity(InParentEntityChain, InClassMetaData);
	ChildArchetype.TemplateEntityPath.Add(InChildName);
	return MakeTemplateEntityObjectPath(ChildArchetype);
}

FName HierarchyLoadingRules::GetArchetypePathChildName(const FSoftObjectPath& InPath)
{
	// None for a path naming a top-level asset (no subobject path)
	const FString SubPath = InPath.GetSubPathString();
	return SubPath.IsEmpty() ? NAME_None : FName(FPackageName::ObjectPathToObjectName(SubPath));
}

bool HierarchyLoadingRules::IsRemovalPlaceholderAppliedByLoading(const Compose::Private::FPrefabInheritanceChain& InOwner, UEntityClassMetaData* InClassMetaData)
{
	// Loading does not apply the removal placeholders of a template entity the prefab inherited, so the child they remove stays
	// (KEB_InheritedTemplateEntityDelaysExternalOverrides)
	// @todo_sg_metadata delete this rule once loading applies the external overrides of an inherited template entity
	for (const Compose::Private::FPrefabLevelPath& TemplatePath : InOwner.LevelPaths)
	{
		const bool bIsStoreOwnPrefab = TemplatePath.PrefabMetaData != nullptr && &TemplatePath.PrefabMetaData->Templates == &InOwner.GetStore();
		if (bIsStoreOwnPrefab && IsTemplateEntityInherited(*TemplatePath.PrefabMetaData, TemplatePath.TemplateEntityPath, InClassMetaData))
		{
			return false;
		}
	}
	return true;
}

bool HierarchyLoadingRules::DoesRemovalPlaceholderRemoveChild(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, FName InChildName, const FSoftObjectPath& InPlaceholderPath, UEntityClassMetaData* InClassMetaData)
{
	if (!IsRemovalPlaceholderAppliedByLoading(InParentEntityChain, InClassMetaData))
	{
		return false;
	}
	return GetInheritedChildArchetypePath(InParentEntityChain, InChildName, InClassMetaData) == InPlaceholderPath;
}

bool HierarchyLoadingRules::IsRemovedByRemovalPlaceholder(const Compose::Private::FPrefabInheritanceChain& InParentEntityChain, FName InChildName, UEntityClassMetaData* InClassMetaData)
{
	if (!InParentEntityChain.HasStoreEntity())
	{
		return false;
	}
	const TArray<FSoftObjectPath>* Removed = InParentEntityChain.GetStore().FindRemovalPlaceholderPaths(InParentEntityChain.StoreEntityId);
	if (Removed == nullptr || !IsRemovalPlaceholderAppliedByLoading(InParentEntityChain, InClassMetaData))
	{
		return false;
	}
	const FSoftObjectPath Archetype = GetInheritedChildArchetypePath(InParentEntityChain, InChildName, InClassMetaData);
	return !Archetype.IsNull() && Removed->Contains(Archetype);
}

FEntityMetaDataId HierarchyLoadingRules::FindChildByName(const FEntityMetaDataStore& InStore, FEntityMetaDataId InParentId, FName InName)
{
	FEntityMetaDataId Found;
	// The first child of the name: two store children share a name only when one sits under an outer the store does not hold
	InStore.ForEachChildBreakable(InParentId, [&InStore, &Found, InName](FEntityMetaDataId Child)
	{
		if (InStore.GetRecord(Child).Name == InName)
		{
			Found = Child;
			return false;
		}
		return true;
	});
	return Found;
}

FEntityMetaDataId HierarchyLoadingRules::FindTemplateEntity(const FEntityMetaDataStore& InTemplates, FTemplateEntityPathView InTemplateEntityPath)
{
	// A class template store has exactly one root: the class default object.
	FEntityMetaDataId Current;
	InTemplates.ForEachRoot([&Current](FEntityMetaDataId Root)
	{
		if (!Current.IsSet())
		{
			Current = Root;
		}
	});
	if (!Current.IsSet())
	{
		return FEntityMetaDataId();
	}

	for (const FName Name : InTemplateEntityPath)
	{
		const FEntityMetaDataId Found = FindChildByName(InTemplates, Current, Name);
		if (!Found.IsSet())
		{
			// This template store has no template entity at these names. Not the same as no base: this prefab never had the entity, or deleted
			// it, and the callers go on to the other levels (GatherClassChainLevels).
			return FEntityMetaDataId();
		}
		Current = Found;
	}

	return Current;
}

} // namespace UE::EntityMetaData
