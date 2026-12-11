// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SceneGraph/Scripting/SceneGraphScripting.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Columns/EntityIdentificationColumns.h"
#include "Component.h"
#include "CoreGlobals.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityNameHelpers.h"
#include "EntityPrefab.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/BlueprintGraphBridge.h"
#include "LevelEntity.h"
#include "MeshEntityComponent.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraph/Scripting/SceneGraphScriptingOverrides.h"
#include "SceneGraph/Scripting/SceneGraphScriptingPrefabs.h"
#include "SceneGraph/Scripting/SceneGraphScriptingVerseAccess.h"
#include "SceneGraphUtil.h"
#include "Templates/NonNullPointer.h"
#include "TransformEntityComponent.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "VerseVM/VVMNames.h"

namespace UE::SceneGraphScripting
{
	void AppendCoverageGaps(TArray<ESceneGraphCoverageGap>& Gaps, const TArray<ESceneGraphCoverageGap>& Other)
	{
		for (const ESceneGraphCoverageGap Gap : Other)
		{
			Gaps.AddUnique(Gap);
		}
	}

	FSceneGraphEntityInfo MakeEntityInfo(verse::entity* Entity)
	{
		FSceneGraphEntityInfo Info;
		Info.Entity = Entity;
		Info.Name = UE::EntityNameHelpers::GetEntityNameWithoutGuid(Entity->GetFName()).ToString();
		Info.UniqueName = ::Verse::Names::UEPropToVerseName(Entity->GetFName());
		Info.EntityClass = Entity->GetClass();
		return Info;
	}

	FSceneGraphEntityComponentInfo MakeComponentInfo(verse::component* Component)
	{
		FSceneGraphEntityComponentInfo Info;
		Info.Component = Component;
		Info.ComponentName = ::Verse::Names::UEPropToVerseName(Component->GetFName());
		Info.ComponentClass = Component->GetClass();
		return Info;
	}

	FSceneGraphPrefabInfo MakePrefabInfo(UEntityPrefab* Prefab)
	{
		FSceneGraphPrefabInfo Out;
		Out.Prefab = Prefab;
		Out.Name = Prefab->GetName();
		Out.GeneratedClass = Prefab->GeneratedClass;
		Out.RootEntity = Cast<UBaseEntity>(Prefab->GeneratedClass->GetDefaultObject());
		Out.ParentClass = Prefab->ParentClass.Get();
		return Out;
	}

	FString GetLevelPackageName(const FLevelRoot& LevelRoot)
	{
		return LevelRoot.Level ? GetNameSafe(LevelRoot.Level->GetPackage()) : GetNameSafe(LevelRoot.Root->GetPackage());
	}

	TArray<FLevelRoot> GatherLevelRoots(UWorld& World)
	{
		TArray<FLevelRoot> Roots;

		// GetLevels() includes the persistent level
		for (ULevel* Level : World.GetLevels())
		{
			if (IsValid(Level) == false)
			{
				continue;
			}

			// Read-only lookup, so a level with no Scene Graph does not get a level-entity actor created for it
			ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Level);
			if (IsValid(LevelEntityActor) == false)
			{
				continue;
			}

			// GetLevelEntity returns a TNotNull, so it cannot sit in a ternary against nullptr
			verse::entity* Root = LevelEntityActor->GetLevelEntity();
			if (IsValid(Root))
			{
				Roots.Add({ Level, Root });
			}
		}

		return Roots;
	}

	UWorld* FindEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	UWorld* GetEditorWorld()
	{
		UWorld* World = FindEditorWorld();
		if (!World)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No editor world is available."));
			return nullptr;
		}
		return World;
	}

	TArray<FLevelRoot> GatherEditorLevelRoots()
	{
		UWorld* World = FindEditorWorld();
		return IsValid(World) ? GatherLevelRoots(*World) : TArray<FLevelRoot>();
	}

	bool RequireEditorLevelRoots(TArray<FLevelRoot>& OutRoots)
	{
		OutRoots = GatherEditorLevelRoots();
		if (!OutRoots.IsEmpty())
		{
			return true;
		}
		UKismetSystemLibrary::RaiseScriptError(TEXT("No level open for editing has a scene graph. Open a map and retry."));
		return false;
	}

	bool ResolveEditorSubtree(const TArray<FLevelRoot>& Roots, verse::entity* Selected, FLevelRoot& OutRoot)
	{
		if (!IsValid(Selected) || Selected->HasAnyFlags(RF_ClassDefaultObject | RF_NeedLoad | RF_NeedPostLoad))
		{
			return false;
		}
		TSet<verse::entity*> Seen;
		for (verse::entity* Ancestor = Selected; IsValid(Ancestor) && !Seen.Contains(Ancestor); Ancestor = Ancestor->GetParentNative())
		{
			Seen.Add(Ancestor);
			if (const FLevelRoot* Root = Roots.FindByPredicate([Ancestor](const FLevelRoot& Entry) { return Entry.Root == Ancestor; }))
			{
				OutRoot = { Root->Level, Selected };
				return true;
			}
		}
		return false;
	}

	UEntityPrefab* GetGeneratingPrefab(const UClass* Class)
	{
		return Class ? Cast<UEntityPrefab>(Class->ClassGeneratedBy) : nullptr;
	}

	const UObject* FindOwningClassDefaultObject(const UObject* InObject)
	{
		for (const UObject* Current = InObject; Current != nullptr; Current = Current->GetOuter())
		{
			if (Current->HasAnyFlags(RF_ClassDefaultObject))
			{
				return Current;
			}
		}
		return nullptr;
	}

	UObject* FindOwningClassDefaultObject(UObject* InObject)
	{
		return const_cast<UObject*>(FindOwningClassDefaultObject(static_cast<const UObject*>(InObject)));
	}

	void VisitEntitySubtree(verse::entity* InRoot, TArray<ESceneGraphCoverageGap>& Gaps, TFunctionRef<void(verse::entity*)> Visitor)
	{
		TArray<verse::entity*> Pending = { InRoot };
		TSet<verse::entity*> Seen;
		TArray<TNonNullPtr<verse::entity>> Children;
		while (!Pending.IsEmpty())
		{
			verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				Gaps.AddUnique(ESceneGraphCoverageGap::InvalidOwnership);
				break;
			}
			Seen.Add(Entity);
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				Gaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
				continue;
			}
			Visitor(Entity);
			Children.Reset();
			Entity->GetEntities(Children);
			for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
			{
				Pending.Push(Children[Index]);
			}
		}
	}

	void CountSubtree(verse::entity* InRoot, int32& OutEntities, int32& OutComponents, int32& OutInstanceRoots,
		TSet<const UEntityPrefab*>* OutDistinctPrefabs, TArray<ESceneGraphCoverageGap>& Gaps)
	{
		TArray<TNonNullPtr<verse::component>> Components;
		VisitEntitySubtree(InRoot, Gaps, [&OutEntities, &OutComponents, &OutInstanceRoots, OutDistinctPrefabs, &Components](verse::entity* Entity)
		{
			++OutEntities;
			Components.Reset();
			Entity->GetComponents(Components);
			OutComponents += Components.Num();
			if (!Entity->HasAnyFlags(RF_ClassDefaultObject))
			{
				if (const UEntityPrefab* InstanceOf = GetGeneratingPrefab(Entity->GetClass()))
				{
					++OutInstanceRoots;
					if (OutDistinctPrefabs)
					{
						OutDistinctPrefabs->Add(InstanceOf);
					}
				}
			}
		});
	}

	/**
	 * Found by reflection rather than by class, so it works for every flavour of Verse asset pointer without this
	 * module depending on them. The first non-null asset reference wins: these wrappers hold one.
	 */
	FString DescribeReferencedAsset(const UObject* InObject)
	{
		for (TFieldIterator<FProperty> It(InObject->GetClass()); It; ++It)
		{
			if (const FSoftObjectProperty* SoftProperty = CastField<FSoftObjectProperty>(*It))
			{
				const FSoftObjectPtr& Value = SoftProperty->GetPropertyValue_InContainer(InObject);
				if (Value.IsNull() == false)
				{
					return Value.ToString();
				}
			}
			else if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(*It))
			{
				const UObject* Value = ObjectProperty->GetObjectPropertyValue_InContainer(InObject);
				if (Value != nullptr && Value->IsAsset())
				{
					return Value->GetPathName();
				}
			}
		}

		return FString();
	}

	// Walks the outer chain rather than the archetype chain, because the template root is the only object carrying
	// RF_ClassDefaultObject and every template child and component is created under its owning entity. A level instance's
	// outers run through ALevelEntity to the world and contain no such root.
	bool IsVersePrefabTemplate(const UObject* Object)
	{
		if (!Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			return false;
		}
		const UObject* Root = FindOwningClassDefaultObject(Object);
		return Root && Root->IsA(verse::entity::StaticClass()) && GetGeneratingPrefab(Root->GetClass()) != nullptr;
	}

	// A Verse prefab's template hierarchy is the one archetype tree that is legitimately editable: it is the asset's
	// contents, not shared engine state.
	bool IsEditableSceneObject(const UObject* Object, const FString& Path)
	{
		if (Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && !IsVersePrefabTemplate(Object))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Refusing to edit the class-default/archetype object '%s'."), *Path));
			return false;
		}
		const UPackage* Package = Object->GetOutermost();
		if (Package == GetTransientPackage() || Package->HasAnyPackageFlags(PKG_CompiledIn))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Refusing to edit the engine/transient object '%s' (not a scene object)."), *Path));
			return false;
		}
		return true;
	}

	bool IsEngineOwnedRoot(verse::entity* Entity)
	{
		ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Entity);
		return Entity->IsA<verse::level_entity>()
			|| (LevelEntityActor && LevelEntityActor->GetLevelEntity() == Entity)
			|| UE::SceneGraphUtil::IsTopRootEntityInWorld(TNotNull<const verse::entity*>(Entity));
	}

	bool IsInheritedPrefabMember(const verse::entity* Entity)
	{
		const UObject* Archetype = Entity->GetArchetype();
		return Archetype && !Archetype->HasAnyFlags(RF_ClassDefaultObject);
	}

	// Not entity::GetRootEntity, which stops at the nearest self-reported root: the entity itself for a placed instance's
	// root, nothing in a template.
	verse::entity* GetHierarchyRoot(verse::entity* Entity)
	{
		if (const ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Entity))
		{
			return LevelEntityActor->GetLevelEntity();
		}
		return Cast<verse::entity>(FindOwningClassDefaultObject(Entity));
	}

	// The tools take the UHT-reflectable UBaseEntity base because verse::entity is not yet usable in reflection.
	verse::entity* ResolveEntity(UBaseEntity* BaseEntity)
	{
		if (!BaseEntity)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No entity was provided."));
			return nullptr;
		}
		verse::entity* Entity = Cast<verse::entity>(BaseEntity);
		if (!Entity)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a Verse Scene Graph entity."), *BaseEntity->GetPathName()));
			return nullptr;
		}
		if (!IsValid(Entity))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Entity '%s' is pending deletion or otherwise invalid."), *Entity->GetPathName()));
			return nullptr;
		}
		return Entity;
	}

	verse::entity* ResolveEditableEntity(UBaseEntity* BaseEntity)
	{
		verse::entity* Entity = ResolveEntity(BaseEntity);
		if (!Entity || !IsEditableSceneObject(Entity, Entity->GetPathName()))
		{
			return nullptr;
		}
		return Entity;
	}

	UE::Editor::DataStorage::RowHandle ResolveVisibilityRow(const verse::entity& Entity)
	{
		using namespace UE::Editor::DataStorage;

		const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		if (!Storage || !Compatibility)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The editor data storage is not available."));
			return InvalidRowHandle;
		}

		const RowHandle Row = Entity.GetWorld() ? Compatibility->FindRowWithCompatibleObjectExplicit(&Entity) : InvalidRowHandle;
		if (Row == InvalidRowHandle)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' is not an entity shown in an editor."), *Entity.GetPathName()));
			return InvalidRowHandle;
		}
		// A row registered this editor tick has no columns yet, so its state can be neither read nor written.
		// The world column comes with a later sync, so its presence shows the row is filled in.
		if (!Storage->IsRowAssigned(Row) || !Storage->HasColumns<FTypedElementWorldColumn>(Row))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("'%s' was created in this editor tick and has no editor visibility yet. Retry from a later call, not in the same script."), *Entity.GetPathName()));
			return InvalidRowHandle;
		}
		return Row;
	}

	bool GatherVisibilityRows(const TArray<verse::entity*>& Entities, UE::Editor::DataStorage::FRowHandleArray& OutRows)
	{
		using namespace UE::Editor::DataStorage;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!Storage)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The editor data storage is not available."));
			return false;
		}
		const FHierarchyHandle Hierarchy = Storage->FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (!Storage->IsValidHierarchyHandle(Hierarchy))
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The editor data storage has no object hierarchy, so nothing was changed."));
			return false;
		}

		// Child entities come from the live objects, since their parent links in the storage lag a reparent by an editor tick.
		bool bSubtreesResolved = true;
		for (verse::entity* Entity : Entities)
		{
			TArray<ESceneGraphCoverageGap> Gaps;
			VisitEntitySubtree(Entity, Gaps, [Storage, Hierarchy, &OutRows, &bSubtreesResolved](verse::entity* Visited)
			{
				const RowHandle EntityRow = bSubtreesResolved ? ResolveVisibilityRow(*Visited) : InvalidRowHandle;
				if (EntityRow == InvalidRowHandle)
				{
					bSubtreesResolved = false;
					return;
				}
				OutRows.Add(EntityRow);
				Storage->IterateChildren(Hierarchy, EntityRow, [&OutRows](const ICoreProvider& Context, RowHandle Child)
				{
					if (!Context.HasColumns<FEntityTag>(Child))
					{
						OutRows.Add(Child);
					}
					return true;
				});
			});
			if (!bSubtreesResolved)
			{
				return false; // Already raised an error.
			}
			if (!Gaps.IsEmpty())
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("An entity under '%s' is invalid or still loading, so nothing was changed."), *Entity->GetPathName()));
				return false;
			}
		}
		return true;
	}

	const verse::entity* FindEnclosingInstanceRoot(const verse::entity* Entity)
	{
		TSet<const verse::entity*> Seen;
		for (const verse::entity* Ancestor = Entity->GetParentNative(); IsValid(Ancestor) && !Seen.Contains(Ancestor); Ancestor = Ancestor->GetParentNative())
		{
			Seen.Add(Ancestor);
			if (GetGeneratingPrefab(Ancestor->GetClass()) != nullptr)
			{
				return Ancestor;
			}
		}
		return nullptr;
	}

	// The engine's object-name deny list, minus the space. Space is removed to keep the behavior from before the Verse
	// naming rules, when entities could have spaces in their names; with the rules on, the Verse check refuses it anyway.
	// Derived, not copied, so later additions to the engine's list still apply.
	FString GetInvalidEntityNameChars()
	{
		return FString(INVALID_OBJECTNAME_CHARACTERS).Replace(TEXT(" "), TEXT(""), ESearchCase::CaseSensitive);
	}

	// Mirrors the picker's own filter in VerseClassTypeRegistry. @hide_in_editor sets CLASS_Hidden / CLASS_HideDropDown;
	// neither is in CLASS_Inherit, so a creator's prefab class never trips it. SKEL_<Asset>_C is one substring away from
	// a path the List tools do hand out, and it is transient and regenerated by every recompile. An entity built on it
	// would hold a dead class. The create gate and the List filter both run off this, so the two cannot drift apart.
	bool IsOfferedClass(const UClass* Class)
	{
		return !Class->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown | CLASS_NewerVersionExists)
			&& !GetBlueprintGraphBridge().IsClassABlueprintSkeleton(Class);
	}

	bool IsClassAllowed(const UClass* Class)
	{
		FClassViewerModule* ClassViewerModule = FModuleManager::GetModulePtr<FClassViewerModule>("ClassViewer");
		if (!ClassViewerModule)
		{
			return true;
		}
		const TSharedPtr<IClassViewerFilter>& GlobalFilter = ClassViewerModule->GetGlobalClassViewerFilter();
		return !GlobalFilter.IsValid() ||
			GlobalFilter->IsClassAllowed(FClassViewerInitializationOptions(), Class, ClassViewerModule->CreateFilterFuncs());
	}

	// Mirrors the editor's verse-class combo: loaded classes (TObjectIterator) UNIONed with on-disk/unloaded classes from
	// the asset registry. The union matters: a just-compiled-but-unsaved Verse class is loaded yet absent from the asset
	// registry, while an unloaded prefab class is in the registry yet not loaded; either source alone under-reports.
	// BaseClass is emitted when it survives the filter: verse::entity is concrete, verse::component abstract.
	FSceneGraphClassList ListSceneGraphClasses(UClass* BaseClass, const FString& NameFilter, int32 MaxResults)
	{
		FSceneGraphClassList Out;
		IAssetRegistry& Registry = IAssetRegistry::GetChecked();
		if (Registry.IsLoadingAssets())
		{
			Out.CoverageGaps.AddUnique(ESceneGraphCoverageGap::AssetRegistryLoading);
		}

		auto Emit = [&Out, &NameFilter, MaxResults](const FString& ClassPath)
		{
			if (ClassPath.IsEmpty())
			{
				return;
			}
			FString ObjectName = ClassPath;
			int32 DotIndex;
			if (ClassPath.FindLastChar(TEXT('.'), DotIndex))
			{
				ObjectName = ClassPath.RightChop(DotIndex + 1);
			}
			const bool bIsPrefab = IsPrefabGeneratedClassPath(ClassPath);
			FString ClassName = ObjectName;
			ClassName.RemoveFromEnd(TEXT("_C"));
			if (!NameFilter.IsEmpty() && !ClassName.Contains(NameFilter))  // default IgnoreCase
			{
				return;
			}
			++Out.NumMatchingClasses;
			if (MaxResults >= 0 && Out.Classes.Num() >= MaxResults)
			{
				return;
			}
			FSceneGraphEntityClassInfo Info;
			Info.ClassPath = FSoftClassPath(ClassPath);
			Info.ClassName = MoveTemp(ClassName);
			Info.bIsPrefab = bIsPrefab;
			Out.Classes.Add(MoveTemp(Info));
		};

		// Loaded classes; IsChildOf is self-inclusive, so BaseClass is a candidate too.
		TSet<FString> InMemoryPaths;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (!Class->IsChildOf(BaseClass))
			{
				continue;
			}
			// Record before filtering: the registry pass sees no class flags, so a rejection would reappear there.
			const FString ClassPath = Class->GetPathName();
			InMemoryPaths.Add(ClassPath);
			if (Class->HasAnyClassFlags(CLASS_Abstract) || !IsOfferedClass(Class) || !IsClassAllowed(Class))
			{
				continue;
			}
			Emit(ClassPath);
		}

		// On-disk / unloaded subclasses, unfiltered: an unloaded entry has no class flags and no class for the host's filter.
		// ResolveClass refuses a stray one at create time.
		TSet<FTopLevelAssetPath> DerivedClassNames;
		Registry.GetDerivedClassNames({ BaseClass->GetClassPathName() }, {}, DerivedClassNames);
		for (const FTopLevelAssetPath& DerivedClassName : DerivedClassNames)
		{
			// A skeleton class is a Blueprint's transient stand-in for its compiled class.
			if (DerivedClassName.GetAssetName().ToString().StartsWith(TEXT("SKEL_")))
			{
				continue;
			}
			if (const FString ClassPath = DerivedClassName.ToString(); !InMemoryPaths.Contains(ClassPath))
			{
				Emit(ClassPath);
			}
		}

		return Out;
	}

	/**
	 * The prefab whose default object owns InEntity's archetype, and whether the archetype is that default object
	 * itself. This is most of what tells inheritance apart from nesting:
	 *
	 *   - an entity authored in the prefab is archetyped to a native class default object -> no prefab;
	 *   - an entity inherited from a base prefab is archetyped to the matching entity inside the base's default
	 *     object -> the base prefab, archetype is not a CDO;
	 *   - the root of a nested instance is archetyped to the nested prefab's default object -> that prefab, archetype
	 *     is a CDO;
	 *   - an entity inside a nested instance is archetyped to an entity inside the nested prefab's default object ->
	 *     that prefab, archetype is not a CDO.
	 *
	 * Only most, because the second and fourth cases coincide whenever a prefab both derives from another and places an
	 * instance of it: same prefab, same non-CDO archetype. The walk settles that pair from ancestry instead; the flag
	 * still separates the first and third, which ancestry cannot.
	 *
	 * UE::SceneGraphUtil::GetPrefab cannot answer any of this: it walks up the parent chain when the archetype chain
	 * yields nothing, so for an inherited entity it reports the derived prefab, not the base.
	 */
	static UEntityPrefab* FindArchetypeOwningPrefab(const verse::entity* InEntity, bool& bOutArchetypeIsDefaultObject)
	{
		bOutArchetypeIsDefaultObject = false;

		const UObject* Archetype = InEntity ? InEntity->GetArchetype() : nullptr;
		const UObject* DefaultObject = FindOwningClassDefaultObject(Archetype);
		if (DefaultObject == nullptr)
		{
			return nullptr;
		}

		bOutArchetypeIsDefaultObject = (DefaultObject == Archetype);
		return GetGeneratingPrefab(DefaultObject->GetClass());
	}

	void FWalkCounters::TallyObject(const UObject* InObject, const FString& InReferencedAsset)
	{
		FClassTally& Tally = ClassTallies.FindOrAdd(InObject->GetClass()->GetPathName());
		Tally.Count++;
		if (InReferencedAsset.IsEmpty() == false)
		{
			Tally.DistinctAssets.Add(InReferencedAsset);
		}
	}

	/**
	 * Counts, and optionally lists, the objects outered to an entity or component. The recursion stops at every entity
	 * and component because the walk reports those itself and attributes their subobjects to them -- without that the
	 * populations under child entities would be counted once per ancestor.
	 */
	static void GatherSubobjects(const UObject* InOwner,
		TArray<FSceneGraphSubobjectInfo>* OutList,
		int32& OutCount,
		FWalkCounters& Counters)
	{
		// Garbage is excluded at the source: an entity deleted through a transaction stays outered here, kept alive by the
		// undo buffer, and is a deletion rather than missing data.
		ForEachObjectWithOuter(InOwner, [OutList, &OutCount, &Counters](UObject* Object)
		{
			if (!IsValid(Object))
			{
				Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidObject);
				return;
			}
			if (Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
				return;
			}
			if (Object->IsA<verse::entity>() || Object->IsA<verse::component>())
			{
				return;
			}

			const FString ReferencedAsset = DescribeReferencedAsset(Object);
			Counters.TallyObject(Object, ReferencedAsset);
			OutCount++;

			int32 NumNested = 0;
			GatherSubobjects(Object, OutList, NumNested, Counters);
			OutCount += NumNested;

			if (OutList != nullptr)
			{
				FSceneGraphSubobjectInfo& Info = OutList->AddDefaulted_GetRef();
				Info.Name = Object->GetName();
				Info.ObjectPath = Object->GetPathName();
				Info.OuterPath = Object->GetOuter()->GetPathName();
				Info.ClassPath = Object->GetClass()->GetPathName();
				Info.ClassName = GetNameSafe(Object->GetClass());
				Info.ReferencedAsset = FSoftObjectPath(ReferencedAsset);
				Info.NumNestedSubobjects = NumNested;
			}
		}, EGetObjectsFlags::None, RF_NoFlags, EInternalObjectFlags::Garbage);
	}

	void EmitClassCounts(const FWalkCounters& Counters, TArray<FSceneGraphClassCount>& OutCounts, int32& OutTotal)
	{
		OutCounts.Reserve(Counters.ClassTallies.Num());
		OutTotal = 0;

		for (const TPair<FString, FWalkCounters::FClassTally>& Pair : Counters.ClassTallies)
		{
			FSceneGraphClassCount& Entry = OutCounts.AddDefaulted_GetRef();
			Entry.ClassPath = FSoftClassPath(Pair.Key);
			Entry.ClassName = FPackageName::ObjectPathToObjectName(Pair.Key);
			Entry.Count = Pair.Value.Count;
			Entry.NumDistinctReferencedAssets = Pair.Value.DistinctAssets.Num();
			OutTotal += Pair.Value.Count;
		}

		OutCounts.Sort([](const FSceneGraphClassCount& Left, const FSceneGraphClassCount& Right)
		{
			// Name breaks ties so repeated calls on an unchanged scene return the same order
			return Left.Count != Right.Count ? Left.Count > Right.Count : Left.ClassPath.ToString() < Right.ClassPath.ToString();
		});
	}

	FWalkOptions MakeWalkOptions(int32 MaxDepth, int32 MaxEntities, bool bIncludeOverrides, bool bDescendIntoNestedInstances,
		bool bIncludeProperties, bool bIncludeSubobjects, bool bWorld)
	{
		FWalkOptions Options;
		Options.MaxDepth = MaxDepth;
		Options.MaxEntities = MaxEntities;
		Options.bIncludeOverrides = bIncludeOverrides;
		Options.bDescendIntoNestedInstances = bDescendIntoNestedInstances;
		Options.bIncludeProperties = bIncludeProperties;
		Options.bIncludeSubobjects = bIncludeSubobjects;
		Options.bWorld = bWorld;
		return Options;
	}

	void WalkEntityTree(verse::entity* RootEntity,
		const UEntityPrefab* Prefab,
		const TSet<const UEntityPrefab*>& ChainSet,
		const UPackage* HomePackage,
		const FWalkOptions& Options,
		TArray<FSceneGraphEntityDescription>& OutEntities,
		FWalkCounters& Counters)
	{
		if (IsValid(RootEntity) == false)
		{
			Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidObject);
			return;
		}

		struct FPending
		{
			verse::entity* Entity = nullptr;
			int32 ParentId = -1;
			int32 Depth = 0;

			/** Set on everything below a prefab instance root, which is what tells nesting apart from inheritance */
			bool bInsideNestedInstance = false;
		};

		// Explicit stack rather than recursion so MaxEntities can stop the walk cleanly, and so the output order is
		// depth-first with children in authored order (pushed reversed, popped forwards)
		TArray<FPending> Stack;
		TSet<verse::entity*> Seen;
		Stack.Push({ RootEntity, -1, 0, false });

		TArray<TNonNullPtr<verse::component>> Components;
		TArray<TNonNullPtr<verse::entity>> Children;

		while (Stack.IsEmpty() == false)
		{
			if (Options.MaxEntities >= 0 && OutEntities.Num() >= Options.MaxEntities)
			{
				Counters.bTruncated = true;
				break;
			}

			const FPending Pending = Stack.Pop(EAllowShrinking::No);
			verse::entity* Entity = Pending.Entity;
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::InvalidOwnership);
				break;
			}
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
				continue;
			}
			Seen.Add(Entity);
			const bool bIsRoot = (Entity == RootEntity);

			FSceneGraphEntityDescription& Node = OutEntities.AddDefaulted_GetRef();
			Node.Id = OutEntities.Num() - 1;
			Node.ParentId = Pending.ParentId;
			Node.Depth = Pending.Depth;
			Node.Entity = MakeEntityInfo(Entity);
			Node.OuterPath = Entity->GetOuter() ? Entity->GetOuter()->GetPathName() : FString();
			Node.ParentEntity = Entity->GetParentNative();
			Counters.TallyObject(Entity, FString());

			// An instance root carries the instanced prefab's generated class. A prefab's own root carries its own generated
			// class and is not an instance of itself; a world walk's root may well be one. Answered before the origin
			// below, which needs it.
			if (Options.bWorld || bIsRoot == false)
			{
				if (UEntityPrefab* InstanceOf = GetGeneratingPrefab(Entity->GetClass()))
				{
					Node.bIsPrefabInstanceRoot = true;
					Node.InstanceOfPrefab = InstanceOf;
					Counters.NumPrefabInstanceRoots++;
				}
			}

			// Origin
			bool bArchetypeIsDefaultObject = false;
			UEntityPrefab* ArchetypePrefab = FindArchetypeOwningPrefab(Entity, bArchetypeIsDefaultObject);

			if (Options.bWorld)
			{
				// In a level there are two kinds of entity: authored in the level, or part of a placed instance
				if (ArchetypePrefab == nullptr)
				{
					Node.Origin = ESceneGraphEntityOrigin::AuthoredHere;
					Counters.NumAuthoredHere++;
				}
				else
				{
					Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
					Node.OriginPrefab = ArchetypePrefab;
				}
			}
			else if (bIsRoot)
			{
				Node.Origin = ESceneGraphEntityOrigin::AuthoredHere;
				Counters.NumAuthoredHere++;
			}
			else if (Pending.bInsideNestedInstance)
			{
				// Ancestry, not the archetype. A prefab that both derives from another and places an instance of it
				// archetypes that instance's interior into the same default object as the entities it inherits, so the
				// archetype alone would call the interior inherited. Being under an instance root settles it.
				Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
				Node.OriginPrefab = ArchetypePrefab;
			}
			else if (Node.bIsPrefabInstanceRoot && bArchetypeIsDefaultObject)
			{
				// A placement made in this prefab: archetyped straight to the instanced prefab's default object. An
				// instance root that came from a base is archetyped inside that base instead and falls through to
				// InheritedFromBase below, which is the truer answer for it -- the placement was not authored here.
				Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
				Node.OriginPrefab = ArchetypePrefab;
			}
			else if (ArchetypePrefab == nullptr || ArchetypePrefab == Prefab)
			{
				Node.Origin = ESceneGraphEntityOrigin::AuthoredHere;
				Counters.NumAuthoredHere++;
			}
			else if (ChainSet.Contains(ArchetypePrefab))
			{
				Node.Origin = ESceneGraphEntityOrigin::InheritedFromBase;
				Node.OriginPrefab = ArchetypePrefab;
				Counters.NumInheritedFromBase++;
			}
			else
			{
				Node.Origin = ESceneGraphEntityOrigin::NestedPrefabInstance;
				Node.OriginPrefab = ArchetypePrefab;
			}

			// Transform
			if (const verse::transform_component* TransformComponent = Entity->GetComponentByType<verse::transform_component>())
			{
				Node.bHasTransformComponent = true;
				if (IsValid(TransformComponent) && !TransformComponent->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
				{
					const FTransform LocalTransform = TransformComponent->GetLocalFTransform();
					Node.bHasLocalTransform = true;
					Node.Translation = LocalTransform.GetTranslation();
					Node.Rotation = LocalTransform.Rotator();
					Node.Scale = LocalTransform.GetScale3D();
				}
				else
				{
					Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::LocalTransformUnavailable);
				}
			}

			// Only meaningful for placed entities; a prefab default object has no position in any world
			if (Options.bWorld && (!Node.bHasTransformComponent || Node.bHasLocalTransform))
			{
				Node.bHasGlobalTransform = true;
				Node.GlobalTranslation = UE::SceneGraphAPI::GetGlobalFTransform(Entity).GetTranslation();
			}

			// Overrides on the entity object itself, then on each component as its own object
			DescribeOverrides(Entity, Node.OverriddenState, Node.Overrides);
			Node.RootOverrideOperation = GetRootOverrideOperation(Entity);
			Counters.NumOverriddenProperties += CountLeafOverrides(Node.Overrides);

			// A prefab's root is its class default object, not a field of anything, so "declared here" has no meaning for
			// it and its override record would report it as inherited
			if (Options.bWorld || bIsRoot == false)
			{
				DescribeFieldAccess(Entity, Node.FieldReadAccess, Node.bFieldDeclaredHere, Node.FieldAccess);
				if (!Node.FieldAccess.bResolved)
				{
					Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::FieldAccessUnresolved);
				}
			}

			if (Options.bIncludeProperties)
			{
				DescribeProperties(Entity, verse::entity::StaticClass(), Node.Properties);
			}

			// Collected either way; dropped here when the caller only wanted the summary state
			if (Options.bIncludeOverrides == false)
			{
				Node.Overrides.Empty();
			}

			Components.Reset();
			Entity->GetComponents(Components);
			for (const TNonNullPtr<verse::component>& Component : Components)
			{
				if (!IsValid(Component.Get()) || Component->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
				{
					Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::NotFullyLoaded);
					continue;
				}
				FSceneGraphComponentDescription& ComponentInfo = Node.Components.AddDefaulted_GetRef();
				ComponentInfo.Component = MakeComponentInfo(Component.Get());
				ComponentInfo.OuterPath = Component->GetOuter() ? Component->GetOuter()->GetPathName() : FString();
				ComponentInfo.RootOverrideOperation = GetRootOverrideOperation(Component.Get());
				Counters.TallyObject(Component.Get(), FString());
				GatherSubobjects(Component.Get(),
					Options.bIncludeSubobjects ? &ComponentInfo.Subobjects : nullptr,
					ComponentInfo.NumSubobjects,
					Counters);
				DescribeOverrides(Component, ComponentInfo.OverriddenState, ComponentInfo.Overrides);
				Counters.NumOverriddenProperties += CountLeafOverrides(ComponentInfo.Overrides);
				DescribeFieldAccess(Component.Get(), ComponentInfo.FieldReadAccess, ComponentInfo.bFieldDeclaredHere, ComponentInfo.FieldAccess);
				if (!ComponentInfo.FieldAccess.bResolved)
				{
					Counters.CoverageGaps.AddUnique(ESceneGraphCoverageGap::FieldAccessUnresolved);
				}

				if (Options.bIncludeProperties)
				{
					DescribeProperties(Component.Get(), verse::component::StaticClass(), ComponentInfo.Properties);
				}

				if (Options.bIncludeOverrides == false)
				{
					ComponentInfo.Overrides.Empty();
				}

				// The settings an authored replication component carries. On an asset IsReplicationEnabled() reduces to the
				// authored EnableReplication, since a default object has no parents to fold in.
				if (const verse::replication_component* ReplicationComponent = Cast<verse::replication_component>(Component.Get()))
				{
					ComponentInfo.bIsReplication = true;
					ComponentInfo.bReplicationEnabled = ReplicationComponent->IsReplicationEnabled();
					ComponentInfo.bAlwaysRelevant = ReplicationComponent->IsAlwaysRelevant();
					ComponentInfo.NetCullDistance = ReplicationComponent->GetNetCullDistance();
				}

				// Collision flags decide whether a marker component on this entity can ever be reached through a physics
				// hit, which is the question a duplicated marker (visual entity and collision proxy both tagged) turns on
				if (const verse::mesh_component* MeshComponent = Cast<verse::mesh_component>(Component.Get()))
				{
					ComponentInfo.bIsMesh = true;
					ComponentInfo.bCollidable = MeshComponent->IsCollidable();
					ComponentInfo.bQueryable = MeshComponent->IsQueryable(Eaccessor{});
					ComponentInfo.bNeverDistanceCull = MeshComponent->GetNeverDistanceCull();
					ComponentInfo.bCastFarShadow = MeshComponent->GetCastFarShadow();
				}
			}

			// Anything else hanging off the entity: the components above were skipped by the recursion, and so were the
			// child entities, which report their own
			GatherSubobjects(Entity,
				Options.bIncludeSubobjects ? &Node.Subobjects : nullptr,
				Node.NumSubobjects,
				Counters);

			// Storage
			const UPackage* EntityPackage = Entity->GetPackage();
			Node.PackageName = GetNameSafe(EntityPackage);
			Node.bInExternalPackage = (HomePackage != nullptr && EntityPackage != HomePackage);
			Node.bIsTopEntityOfExternalPackage = Entity->IsPackageExternal();
			if (Node.bInExternalPackage)
			{
				Counters.NumEntitiesInExternalPackages++;
			}

			// Children
			Children.Reset();
			Entity->GetEntities(Children);
			Node.NumChildren = Children.Num();

			if (Children.IsEmpty())
			{
				continue;
			}

			// A caller who names an instance root as the walk's root wants its contents, so the omission applies below it
			if (Node.bIsPrefabInstanceRoot && bIsRoot == false && Options.bDescendIntoNestedInstances == false)
			{
				Node.ChildrenOmitted = ESceneGraphChildrenOmission::NestedPrefabInstance;
				continue;
			}

			if (Options.MaxDepth >= 0 && Pending.Depth >= Options.MaxDepth)
			{
				Node.ChildrenOmitted = ESceneGraphChildrenOmission::MaxDepth;
				continue;
			}

			// A prefab's own root is never flagged as an instance root, so this only starts counting at a real nesting
			const bool bChildrenInsideNestedInstance = Pending.bInsideNestedInstance || Node.bIsPrefabInstanceRoot;

			for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
			{
				Stack.Push({ Children[Index], Node.Id, Pending.Depth + 1, bChildrenInsideNestedInstance });
			}
		}
	}
}
