// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraph/SceneGraphEditorSubsystem.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Component.h"
#include "Editor.h"
#include "Engine/BlueprintCompileOptions.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityNameHelpers.h"
#include "EntityPrefab.h"
#include "IAssetTools.h"
#include "Internationalization/Text.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet2/BlueprintEditorBridge.h"
#include "Kismet2/BlueprintGraphBridge.h"
#include "LevelEntity.h"
#include "Math/Box.h"
#include "Math/BoxSphereBounds.h"
#include "Misc/NotNull.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "Prefabs/EntityPrefabEditorMode.h"
#include "SceneGraph/SceneGraphInspectionUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "SimulationEntity.h"
#include "Templates/SubclassOf.h"
#include "TransformEntityComponent.h"
#include "UObject/NameTypes.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphEditorSubsystem)

#define LOCTEXT_NAMESPACE "SceneGraphEditorSubsystem"

namespace UE::SceneGraphEditorSubsystem::Private
{
	// Returns the current editor world, or null (with a raised error) if none is available.
	static UWorld* GetEditorWorld()
	{
		UWorld* World = UE::SceneGraphInspection::FindEditorWorld();
		if (!World)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No editor world is available."));
			return nullptr;
		}
		return World;
	}

	static UE::SceneGraphInspection::FWalkOptions MakeWalkOptions(int32 MaxDepth, int32 MaxEntities, bool bIncludeOverrides,
		bool bDescendIntoNestedInstances, bool bIncludeProperties, bool bIncludeSubobjects, bool bWorld)
	{
		UE::SceneGraphInspection::FWalkOptions Options;
		Options.MaxDepth = MaxDepth;
		Options.MaxEntities = MaxEntities;
		Options.bIncludeOverrides = bIncludeOverrides;
		Options.bDescendIntoNestedInstances = bDescendIntoNestedInstances;
		Options.bIncludeProperties = bIncludeProperties;
		Options.bIncludeSubobjects = bIncludeSubobjects;
		Options.bWorld = bWorld;
		return Options;
	}

	// An entry is intermediate only when a returned entry sits below it: a member of its struct, or an element added to
	// or removed from its container. The details panel's filter can drop every child, and the entry is then the change.
	static void MarkIntermediateOverrides(TArray<FSceneGraphOverrideEntry>& Entries, const TArray<const FProperty*>& EntryProperties)
	{
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			FSceneGraphOverrideEntry& Entry = Entries[Index];
			if (Entry.Operation != ESceneGraphOverrideOperation::Modified)
			{
				continue;
			}
			const FStructProperty* StructProperty = CastField<FStructProperty>(EntryProperties[Index]);
			for (int32 Other = 0; Other < Entries.Num() && !Entry.bIntermediate; ++Other)
			{
				if (Other == Index || Entries[Other].Object != Entry.Object)
				{
					continue;
				}
				const bool bMember = StructProperty && EntryProperties[Other]->GetOwnerStruct() == StructProperty->Struct.Get();
				const bool bElement = EntryProperties[Other] == EntryProperties[Index] && Entries[Other].SubObject != nullptr;
				Entry.bIntermediate = bMember || bElement;
			}
		}
	}

	// The engine's object-name deny list, minus the space, which resolves fine in an entity name and
	// which the outliner's own rename accepts. Derived, not copied, so later additions still apply.
	static FString GetInvalidEntityNameChars()
	{
		return FString(INVALID_OBJECTNAME_CHARACTERS).Replace(TEXT(" "), TEXT(""), ESearchCase::CaseSensitive);
	}

	// True for an entity or component in a Verse prefab's template hierarchy: the prefab asset's
	// contents, held in its generated class's default object. Walks the outer chain rather than the
	// archetype chain, because the template root is the only object carrying RF_ClassDefaultObject and
	// every template child and component is created under its owning entity. A level instance's outers
	// run through ALevelEntity to the world and contain no such root.
	static bool IsVersePrefabTemplate(const UObject* Object)
	{
		if (!Object->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			return false;
		}
		const UObject* Root = UE::SceneGraphInspection::FindOwningClassDefaultObject(Object);
		return Root && Root->IsA(verse::entity::StaticClass()) && UE::SceneGraphInspection::GetGeneratingPrefab(Root->GetClass()) != nullptr;
	}

	// Rejects objects that aren't an editable scene object: class-default/archetype objects (editing
	// them mutates process-wide defaults) and objects in a /Script or transient package (engine
	// state, never a scene edit). A Verse prefab's template hierarchy is the one archetype tree that is
	// legitimately editable: it is the asset's contents, not shared engine state.
	static bool IsEditableSceneObject(const UObject* Object, const FString& Path)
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

	static bool IsEngineOwnedRoot(verse::entity* Entity)
	{
		ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Entity);
		return Entity->IsA<verse::level_entity>()
			|| (LevelEntityActor && LevelEntityActor->GetLevelEntity() == Entity)
			|| UE::SceneGraphUtil::IsTopRootEntityInWorld(TNotNull<const verse::entity*>(Entity));
	}

	// An instance's own root has the class CDO as its archetype, so it is not an inherited member.
	static bool IsInheritedPrefabMember(const verse::entity* Entity)
	{
		const UObject* Archetype = Entity->GetArchetype();
		return Archetype && !Archetype->HasAnyFlags(RF_ClassDefaultObject);
	}

	// The top of the entity's own hierarchy: the level's root entity, or a prefab's template root,
	// which carries RF_ClassDefaultObject. Not entity::GetRootEntity, which stops at the nearest
	// self-reported root: the entity itself for a placed instance's root, nothing in a template.
	static verse::entity* GetHierarchyRoot(verse::entity* Entity)
	{
		if (const ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Entity))
		{
			return LevelEntityActor->GetLevelEntity();
		}
		return Cast<verse::entity>(UE::SceneGraphInspection::FindOwningClassDefaultObject(Entity));
	}

	// Downcasts + validates a reflectable entity handle to the concrete Verse entity: non-null,
	// actually a verse::entity, and not pending deletion. Null on rejection (raised). The tools take the
	// UHT-reflectable UBaseEntity base because verse::entity is not yet usable in reflection. Archetypes
	// are admitted without qualification, because a prefab's own contents are as valid a subject as an
	// instance placed in a level.
	static verse::entity* ResolveEntity(UBaseEntity* BaseEntity)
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

	// ResolveEntity, narrowed to an editable scene object. Null on rejection (raised).
	static verse::entity* ResolveEditableEntity(UBaseEntity* BaseEntity)
	{
		verse::entity* Entity = ResolveEntity(BaseEntity);
		if (!Entity || !IsEditableSceneObject(Entity, Entity->GetPathName()))
		{
			return nullptr;
		}
		return Entity;
	}

	using UE::SceneGraphInspection::IsPrefabGeneratedClassPath;
	using UE::SceneGraphInspection::MakeComponentInfo;
	using UE::SceneGraphInspection::MakeEntityInfo;
	using UE::SceneGraphInspection::MakePrefabInfo;

	// The one definition of "a class the editor offers", mirroring the picker's own filter in
	// VerseClassTypeRegistry. @hide_in_editor sets CLASS_Hidden / CLASS_HideDropDown; neither is in
	// CLASS_Inherit, so a creator's prefab class never trips it. SKEL_<Asset>_C is one substring away from
	// a path the List tools do hand out, and it is transient and regenerated by every recompile.
	// An entity built on it would hold a dead class. The create gate and the List filter both run off this,
	// so the two cannot drift apart on these flags. A prefab created from level_entity is not hidden either, yet it
	// can only ever replace a level's level_entity, so it is not offered as an entity class.
	static bool IsOfferedClass(const UClass* Class)
	{
		return !Class->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown | CLASS_NewerVersionExists)
			&& !GetBlueprintGraphBridge().IsClassABlueprintSkeleton(Class)
			&& !Class->IsChildOf<verse::level_entity>();
	}

	// Asks the global Class Viewer filter the editor's class pickers consult. A host that restricts which
	// classes are available registers it; with none registered, every class is allowed.
	static bool IsClassAllowed(const UClass* Class)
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

	// How strictly a class argument is checked.
	enum class EClassUse : uint8
	{
		// For an object that already exists: any concrete class of the right kind.
		Existing,
		// For a new object: the class must also be one the editor offers and the host allows.
		New,
	};

	// Returns the class as the Verse type it must be, or null (raised). ExtraOfferedClass is a hidden class accepted anyway.
	// TSubclassOf<> only guarantees the reflectable base, and the engine create/attach paths check()-crash on a null or abstract class.
	template <typename VerseType>
	static TSubclassOf<VerseType> ResolveClass(UClass* Class, const TCHAR* Kind, EClassUse Use, const UClass* ExtraOfferedClass = nullptr)
	{
		if (!Class)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No %s class was provided."), Kind));
			return nullptr;
		}
		const TSubclassOf<VerseType> VerseClass = Class;
		if (!VerseClass)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("The class '%s' is not a Verse Scene Graph %s class."), *Class->GetPathName(), Kind));
			return nullptr;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("The %s class '%s' is abstract."), Kind, *Class->GetPathName()));
			return nullptr;
		}
		if (Use == EClassUse::Existing)
		{
			return VerseClass;
		}

		// Superseded goes first because the generator also stamps the hidden flags on a dead Verse class, which is merely out of date.
		// The last arm is unconditional, so a term added to IsOfferedClass still refuses.
		if (!IsOfferedClass(Class) && Class != ExtraOfferedClass)
		{
			if (Class->HasAnyClassFlags(CLASS_NewerVersionExists))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("'%s' has been superseded by a newer compiled version; re-list the classes to get the current one."), 
					*Class->GetPathName()));
			}
			else if (Class->HasAnyClassFlags(CLASS_Hidden | CLASS_HideDropDown))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("'%s' is an engine-internal %s class that the editor does not offer; pick one the matching List tool reports."),
						*Class->GetPathName(), Kind));
			}
			else if (Class->IsChildOf<verse::level_entity>() && !GetBlueprintGraphBridge().IsClassABlueprintSkeleton(Class))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("'%s' is a level prefab class; it can only replace a level's level entity."), *Class->GetPathName()));
			}
			else
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("'%s' is a Blueprint skeleton %s class, not the compiled one; pick one the matching List tool reports."),
						*Class->GetPathName(), Kind));
			}
			return nullptr;
		}
		if (!IsClassAllowed(Class))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("The %s class '%s' is not allowed to be used here."), Kind, *Class->GetPathName()));
			return nullptr;
		}
		return VerseClass;
	}

	// Enumerates the concrete subclasses of BaseClass for the class-discovery tools, mirroring the
	// editor's verse-class combo: loaded classes (TObjectIterator) UNIONed with on-disk/unloaded
	// classes from the asset registry. The union matters: a just-compiled-but-unsaved Verse class
	// is loaded yet absent from the asset registry, while an unloaded prefab class is in the registry yet
	// not loaded; either source alone under-reports. Every emitted class is a concrete subclass of
	// BaseClass, so it feeds the create/attach tools directly as the FSoftClassPath the caller passes back.
	// BaseClass is emitted when it survives the filter: verse::entity is concrete, verse::component abstract.
	static FSceneGraphClassList ListSceneGraphClasses(UClass* BaseClass, const FString& NameFilter, int32 MaxResults)
	{
		using namespace UE::SceneGraphInspection;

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
		// ResolveClass refuses a stray one at create time. Level prefabs are the exception: the registry knows which
		// unloaded classes derive from level_entity, so they are kept out of the list as they are out of CreateEntity.
		TSet<FTopLevelAssetPath> DerivedClassNames;
		Registry.GetDerivedClassNames({ BaseClass->GetClassPathName() }, {}, DerivedClassNames);
		TSet<FTopLevelAssetPath> LevelEntityClassNames;
		Registry.GetDerivedClassNames({ verse::level_entity::StaticClass()->GetClassPathName() }, {}, LevelEntityClassNames);
		for (const FTopLevelAssetPath& DerivedClassName : DerivedClassNames)
		{
			// A skeleton class is a Blueprint's transient stand-in for its compiled class.
			if (DerivedClassName.GetAssetName().ToString().StartsWith(TEXT("SKEL_")) || LevelEntityClassNames.Contains(DerivedClassName))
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

	// A prefab asset is a BP as UEntityPrefab derives from UBlueprint. The scene graph is not itself
	// Blueprint-based but editing a prefab means compiling one, so the Blueprint compiler's rules
	// govern the checks and transactions of the prefab tools.

	// Compiling a prefab reinstances its class, which would tear live instances out from under a
	// running session; asset creation during play is equally unwanted. Every mutating prefab tool refuses.
	static bool ValidateNoPlaySession()
	{
		if (GEditor && (GEditor->PlayWorld || GEditor->bIsSimulatingInEditor))
		{
			UKismetSystemLibrary::RaiseScriptError(
				TEXT("Not available while a play session is running. Stop the session first."));
			return false;
		}
		return true;
	}

	// Validates a prefab handle: non-null and not pending deletion. Null on rejection (raised).
	static UEntityPrefab* ResolvePrefabHandle(UEntityPrefab* Prefab)
	{
		if (!Prefab)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No prefab was provided."));
			return nullptr;
		}
		if (!IsValid(Prefab))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Prefab '%s' is pending deletion or otherwise invalid."), *Prefab->GetPathName()));
			return nullptr;
		}
		return Prefab;
	}

	// Validates a prefab handle and its generated class. Null on rejection (raised). A prefab whose
	// class failed to generate has no contents and no instantiable type, and the engine's prefab
	// paths CastChecked it, so it is refused here rather than crashed on later.
	static UEntityPrefab* ResolvePrefab(UEntityPrefab* Prefab)
	{
		UEntityPrefab* Resolved = ResolvePrefabHandle(Prefab);
		if (!Resolved)
		{
			return nullptr;
		}
		if (!Resolved->GeneratedClass)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Prefab '%s' has no generated class; it needs to be recompiled before it can be used."),
				*Resolved->GetPathName()));
			return nullptr;
		}
		return Resolved;
	}

	// Validates that an entity is a prefab instance placed in a level - the subject the reset, break and
	// override tools act on. Null on rejection (raised).
	//
	// IsPrefabInstanceRoot only asks whether the entity's archetype is a prefab class default object,
	// which is also true of a prefab template that itself derives from another prefab. Acting on one of
	// those would rewrite the asset's own contents - BreakPrefab recreates the entity - so a template is
	// refused. IsTemplate walks the outer chain, so the refusal holds whether or not the prefab is open
	// in its editor, where its contents do sit in a world.
	static verse::entity* ResolvePlacedPrefabInstance(UBaseEntity* BaseEntity)
	{
		verse::entity* Entity = ResolveEntity(BaseEntity);
		if (!Entity)
		{
			return nullptr;
		}
		if (Entity->IsTemplate() || !Entity->GetWorld())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not placed in a level; this acts on a prefab instance in the scene, not on a "
					"prefab's own contents."), *Entity->GetPathName()));
			return nullptr;
		}
		if (!UE::SceneGraphUtil::IsPrefabInstanceRoot(Entity))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not the root entity of a prefab instance."), *Entity->GetPathName()));
			return nullptr;
		}
		return Entity;
	}

	// The nearest ancestor that is a prefab instance root, or null. Guarded like the other ancestor walks: a looping or
	// invalid parent chain ends the search.
	static const verse::entity* FindEnclosingInstanceRoot(const verse::entity* Entity)
	{
		TSet<const verse::entity*> Seen;
		for (const verse::entity* Ancestor = Entity->GetParentNative(); IsValid(Ancestor) && !Seen.Contains(Ancestor); Ancestor = Ancestor->GetParentNative())
		{
			Seen.Add(Ancestor);
			if (UE::SceneGraphInspection::GetGeneratingPrefab(Ancestor->GetClass()) != nullptr)
			{
				return Ancestor;
			}
		}
		return nullptr;
	}

	// True when the cap can hold a chain's own source. Raises otherwise.
	static bool ValidateMaxChainDepth(int32 MaxChainDepth)
	{
		if (MaxChainDepth < 1)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("MaxChainDepth must be positive: it counts the object itself."));
			return false;
		}
		return true;
	}

	static FSceneGraphPackingPackage DescribePackingPackage(IAssetRegistry& Registry, FName PackageName)
	{
		FSceneGraphPackingPackage Result;
		Result.PackageName = PackageName.ToString();
		FAssetPackageData Data;
		if (Registry.TryGetAssetPackageData(PackageName, Data) == UE::AssetRegistry::EExists::Exists)
		{
			Result.RegistryDiskSize = Data.DiskSize;
		}
		const UPackage* Package = FindPackage(nullptr, *Result.PackageName);
		Result.bLoaded = Package != nullptr;
		Result.bDirty = Package && Package->IsDirty();
		return Result;
	}

	// Adds one object of a placement's root, the entity or one of its components, to the placement's override counts.
	static void CountRootOverrides(FSceneGraphPackingPlacement& Placement, UObject* Object)
	{
		FOverridableManager* Manager = FOverridableManager::TryGet();
		if (!IsValid(Object) || Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad) || !Manager || !Manager->IsEnabled(Object))
		{
			++Placement.NumRootUntrackedObjects;
			return;
		}
		FString State;
		TArray<FSceneGraphOverrideEntry> Overrides;
		UE::SceneGraphInspection::DescribeOverrides(Object, State, Overrides);
		Placement.NumRootOverrides += UE::SceneGraphInspection::CountLeafOverrides(Overrides);
		Placement.NumRootPlacementOverrides += UE::SceneGraphInspection::CountPlacementOverrides(Object, Overrides);
		if (const FOverriddenPropertySet* Set = Manager->GetOverriddenProperties(Object))
		{
			const EOverriddenPropertyOperation Operation = Set->GetRootOverriddenPropertyNode().GetOperation();
			Placement.NumRootWholeObjectOverrides += Operation != EOverriddenPropertyOperation::None && Operation != EOverriddenPropertyOperation::Modified ? 1 : 0;
		}
	}

	// Returns the class a new prefab derives from, or null (raised). An omitted class means the plain entity base.
	// The hidden flags are not in CLASS_Inherit, so a prefab of any other hidden base would itself be placeable.
	// simulation_entity is hidden but accepted, as the editor's Simulation Prefab factory derives from it.
	// level_entity is hidden but accepted while LevelEntity.AllowLevelEntityPrefabs is set, as the Level Prefab factory
	// derives from it; the resulting level prefab is kept out of the class lists, so it is never placeable either.
	static TSubclassOf<verse::entity> ResolvePrefabParentClass(TSubclassOf<UBaseEntity> ParentClass)
	{
		if (!ParentClass)
		{
			return verse::entity::StaticClass();
		}
		if (UE::LevelEntityStatics::bAllowLevelEntityPrefabs && ParentClass->IsChildOf<verse::level_entity>())
		{
			// The exemption covers the hidden base and compiled level prefabs only; a skeleton or superseded class still
			// meets the usual refusals.
			const bool bCurrentClass = !ParentClass->HasAnyClassFlags(CLASS_NewerVersionExists)
				&& !GetBlueprintGraphBridge().IsClassABlueprintSkeleton(ParentClass.Get());
			return ResolveClass<verse::entity>(ParentClass.Get(), TEXT("entity"), EClassUse::New, bCurrentClass ? ParentClass.Get() : nullptr);
		}
		return ResolveClass<verse::entity>(ParentClass.Get(), TEXT("entity"), EClassUse::New, verse::simulation_entity::StaticClass());
	}

	// True when the mount point (without slashes) can hold assets, which read-only ones such as /Temp cannot.
	static bool IsWritableContentRoot(const FName MountRoot)
	{
		if (MountRoot.IsNone())
		{
			return false;
		}
		TArray<FString> WritableRoots;
		FPackageName::QueryRootContentPaths(WritableRoots, /*bIncludeReadOnlyRoots=*/ false, /*bWithoutLeadingSlashes=*/ true, /*bWithoutTrailingSlashes=*/ true);
		return WritableRoots.Contains(MountRoot.ToString());
	}

	// Returns the open level's mount without slashes, as UEFN mounts the project under its own id rather than /Game.
	// A mount that cannot hold assets, such as /Temp for an unsaved level, falls back to Game.
	static FString GetProjectContentRoot()
	{
		if (const UWorld* World = UE::SceneGraphInspection::FindEditorWorld())
		{
			const FName MountRoot = FPackageName::GetPackageMountPoint(World->GetPackage()->GetName());
			if (IsWritableContentRoot(MountRoot))
			{
				return MountRoot.ToString();
			}
		}
		return TEXT("Game");
	}

	// Builds the package name for a NEW prefab asset from a caller-supplied folder and name, checking
	// both. Nothing may be there yet: CreateBlueprint check()-crashes on a name collision instead of
	// failing gracefully. Empty on rejection (raised).
	static FString MakeNewPrefabPackageName(const FString& FolderPath, const FString& AssetName)
	{
		if (AssetName.IsEmpty())
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("No asset name was provided."));
			return FString();
		}

		// A separator in the name would otherwise pass as extra path nesting, so the name is checked on
		// its own too, as the editor's own asset creation does.
		FText NameReason;
		if (!FName(*AssetName).IsValidObjectName(NameReason))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a valid asset name: %s Pass the folder in FolderPath, not in AssetName."),
				*AssetName, *NameReason.ToString()));
			return FString();
		}

		// A folder already rooted at a mount point is taken as-is; anything else is relative to the
		// open level's content root, which is where a creator's assets belong.
		FString Folder = FolderPath;
		Folder.TrimStartAndEndInline();
		Folder.RemoveFromEnd(TEXT("/"));
		if (!Folder.StartsWith(TEXT("/")))
		{
			const FString Root = GetProjectContentRoot();
			Folder = Folder.IsEmpty()
				? FString::Printf(TEXT("/%s"), *Root)
				: FString::Printf(TEXT("/%s/%s"), *Root, *Folder);
		}

		const FString PackageName = FString::Printf(TEXT("%s/%s"), *Folder, *AssetName);
		// Checks the root itself, since IsValidLongPackageName's reason for a bad root lists every mounted root.
		if (!IsWritableContentRoot(FPackageName::GetPackageMountPoint(PackageName)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a valid asset path: it is not under a content root that can hold assets. "
					"Pass a folder relative to '/%s', or one under another writable root."),
				*PackageName, *GetProjectContentRoot()));
			return FString();
		}
		FText Reason;
		if (!FPackageName::IsValidLongPackageName(PackageName, /*bIncludeReadOnlyRoots=*/ false, &Reason))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a valid asset path: %s"), *PackageName, *Reason.ToString()));
			return FString();
		}
		// Refuses folders the host keeps read-only below the mounted roots, as UEFN does for all but the open project's own.
		if (!IAssetTools::Get().AllPassWritableFolderFilter({ Folder }))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not writable in this project; pass a folder relative to '/%s'."),
				*Folder, *GetProjectContentRoot()));
			return FString();
		}

		const FString ObjectPath = FString::Printf(TEXT("%s.%s"), *PackageName, *AssetName);
		if (FPackageName::DoesPackageExist(PackageName) || FindObject<UObject>(nullptr, *ObjectPath))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("An asset already exists at '%s'."), *PackageName));
			return FString();
		}
		return PackageName;
	}
}

UObject* USceneGraphEditorSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<USceneGraphEditorSubsystem>() : nullptr;
}

FSceneGraphEntityList USceneGraphEditorSubsystem::ListEntities(UBaseEntity* RootEntity, const FString& NameFilter,
	UEntityPrefab* InstanceOfPrefabFilter, bool bRecursive, int32 MaxResults) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;
	using namespace UE::SceneGraphInspection;

	FSceneGraphEntityList Out;

	const UEntityPrefab* Prefab = nullptr;
	if (InstanceOfPrefabFilter)
	{
		Prefab = ResolvePrefab(InstanceOfPrefabFilter);
		if (!Prefab)
		{
			return Out;
		}
	}

	// The roots to walk under: a specific entity when given, else the root of every
	// loaded level (persistent + streaming sublevels each have their own ALevelEntity).
	TArray<verse::entity*> Roots;
	if (RootEntity)
	{
		verse::entity* VerseRoot = ResolveEditableEntity(RootEntity);
		if (!VerseRoot)
		{
			return Out;
		}
		Roots.Add(VerseRoot);
	}
	else
	{
		UWorld* World = GetEditorWorld();
		if (!World)
		{
			return Out;
		}
		// A level with no Scene Graph simply has none.
		for (const FLevelRoot& LevelRoot : GatherLevelRoots(*World))
		{
			Roots.Add(LevelRoot.Root);
		}
	}

	auto Collect = [&Out, &NameFilter, MaxResults, Prefab](verse::entity* Entity)
	{
		if (Prefab && GetGeneratingPrefab(Entity->GetClass()) != Prefab)
		{
			return;
		}
		FSceneGraphEntityInfo Info = MakeEntityInfo(Entity);
		if (!NameFilter.IsEmpty() && !Info.DisplayName.Contains(NameFilter))
		{
			return;
		}
		++Out.NumMatchingEntities;
		if (MaxResults >= 0 && Out.Entities.Num() >= MaxResults)
		{
			return;
		}
		Out.Entities.Add(MoveTemp(Info));
	};

	for (verse::entity* Root : Roots)
	{
		if (bRecursive)
		{
			// The root is the scope of the search, not one of its results.
			VisitEntitySubtree(Root, Out.CoverageGaps, [Root, &Collect](verse::entity* Entity)
			{
				if (Entity != Root)
				{
					Collect(Entity);
				}
			});
		}
		else
		{
			for (TNonNullPtr<verse::entity> Child : Root->GetEntities())
			{
				Collect(Child);
			}
		}
	}

	return Out;
}

FSceneGraphWorldTree USceneGraphEditorSubsystem::DescribeWorld(UBaseEntity* RootEntity, int32 MaxDepth, int32 MaxEntities,
	bool bIncludeOverrides, bool bDescendIntoNestedInstances, bool bIncludeProperties, bool bIncludeSubobjects) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;
	using namespace UE::SceneGraphInspection;

	FSceneGraphWorldTree Tree;

	const FWalkOptions Options = MakeWalkOptions(MaxDepth, MaxEntities, bIncludeOverrides, bDescendIntoNestedInstances, bIncludeProperties, bIncludeSubobjects, /*bWorld=*/ true);

	TArray<FLevelRoot> Roots;
	if (RootEntity == nullptr)
	{
		if (!RequireEditorLevelRoots(Roots))
		{
			return Tree;
		}
	}
	else
	{
		verse::entity* Selected = ResolveEntity(RootEntity);
		if (Selected == nullptr)
		{
			return Tree;
		}
		FLevelRoot SelectedRoot;
		if (!ResolveEditorSubtree(GatherEditorLevelRoots(), Selected, SelectedRoot))
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("Root is not an entity in the loaded editor scene: ") + Selected->GetPathName());
			return Tree;
		}
		Roots.Add(SelectedRoot);
	}

	TSet<const UEntityPrefab*> DistinctPrefabs;
	const TSet<const UEntityPrefab*> NoChain;
	FWalkCounters Counters;

	TArray<TNonNullPtr<verse::entity>> Children;
	for (const FLevelRoot& LevelRoot : Roots)
	{
		FSceneGraphWorldLevelInfo& Info = Tree.Levels.AddDefaulted_GetRef();
		Info.LevelPackage = GetLevelPackageName(LevelRoot);
		Info.Root = MakeEntityInfo(LevelRoot.Root);

		Children.Reset();
		LevelRoot.Root->GetEntities(Children);
		Info.NumChildren = Children.Num();

		// Expanded counts ignore the walk's limits on purpose: they are the size of the thing, whatever slice was asked
		// for. Gathered for every level even after the walk has stopped, so truncating the entities does not also shrink
		// the world the caller is told about.
		CountSubtree(LevelRoot.Root, Info.NumEntitiesExpanded, Info.NumComponentsExpanded, Info.NumPrefabInstanceRoots, &DistinctPrefabs, Tree.CoverageGaps);
		Tree.NumEntitiesExpanded += Info.NumEntitiesExpanded;

		if (Counters.bTruncated == false)
		{
			const UPackage* HomePackage = LevelRoot.Level ? LevelRoot.Level->GetPackage() : LevelRoot.Root->GetPackage();
			WalkEntityTree(LevelRoot.Root, nullptr, NoChain, HomePackage, Options, Tree.Entities, Counters);
		}
	}

	EmitClassCounts(Counters, Tree.ObjectClassCounts, Tree.NumObjectsTotal);

	Tree.NumEntitiesReturned = Tree.Entities.Num();
	Tree.bTruncated = Counters.bTruncated;
	AppendCoverageGaps(Tree.CoverageGaps, Counters.CoverageGaps);
	Tree.NumAuthoredInLevel = Counters.NumAuthoredHere;
	Tree.NumPrefabInstanceRoots = Counters.NumPrefabInstanceRoots;
	Tree.NumDistinctPrefabs = DistinctPrefabs.Num();
	Tree.NumOverriddenProperties = Counters.NumOverriddenProperties;
	Tree.NumEntitiesInExternalPackages = Counters.NumEntitiesInExternalPackages;

	return Tree;
}

TArray<FSceneGraphEntityComponentInfo> USceneGraphEditorSubsystem::GetComponents(UBaseEntity* Entity) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	TArray<FSceneGraphEntityComponentInfo> Out;

	verse::entity* VerseEntity = ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return Out;
	}

	for (TNonNullPtr<verse::component> Component : VerseEntity->GetComponents())
	{
		Out.Add(MakeComponentInfo(Component));
	}

	return Out;
}

FSceneGraphClassList USceneGraphEditorSubsystem::ListEntityClasses(const FString& NameFilter, int32 MaxResults) const
{
	return UE::SceneGraphEditorSubsystem::Private::ListSceneGraphClasses(verse::entity::StaticClass(), NameFilter, MaxResults);
}

FSceneGraphClassList USceneGraphEditorSubsystem::ListComponentClasses(const FString& NameFilter, int32 MaxResults) const
{
	return UE::SceneGraphEditorSubsystem::Private::ListSceneGraphClasses(verse::component::StaticClass(), NameFilter, MaxResults);
}

FSceneGraphEntityInfo USceneGraphEditorSubsystem::CreateEntity(
	TSubclassOf<UBaseEntity> EntityClass,
	const FTransform& Transform,
	const FString& Name,
	UBaseEntity* ParentEntity)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphEntityInfo Out;

	const TSubclassOf<verse::entity> VerseEntityClass = ResolveClass<verse::entity>(EntityClass.Get(), TEXT("entity"), EClassUse::New);
	if (!VerseEntityClass)
	{
		return Out;
	}

	// Resolve parent/level and pre-validate parenting. The engine create path check()-crashes on
	// a bad combination, so surface CanParentInstance's reason as a tool error instead.
	verse::entity* Parent = nullptr;
	ULevel* Level = nullptr;
	if (ParentEntity)
	{
		Parent = ResolveEditableEntity(ParentEntity);
		if (!Parent)
		{
			return Out;
		}
		FText Error;
		if (!UE::SceneGraphUtil::CanParentInstance(TNotNull<const verse::entity*>(Parent), VerseEntityClass, &Error))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Cannot create entity under '%s': %s"), *Parent->GetPathName(), *Error.ToString()));
			return Out;
		}
	}
	else
	{
		UWorld* World = GetEditorWorld();
		if (!World)
		{
			return Out;
		}
		Level = World->PersistentLevel;
		if (!Level)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("The editor world has no persistent level."));
			return Out;
		}
		FText Error;
		if (!UE::SceneGraphUtil::CanParentInstance(TNotNull<const ULevel*>(Level), VerseEntityClass, &Error))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Cannot create entity in the level: %s"), *Error.ToString()));
			return Out;
		}
	}

	// One undoable action: the engine create path Modify()s / notifies but opens no transaction itself.
	FScopedTransaction Transaction(LOCTEXT("CreateEntity", "Create Entity"));
	// A prefab template belongs to no level, and the level-based create path resolves the parent's level unconditionally.
	// Build the child directly under the template parent instead. Name is a prefix here (the engine uniquifies it).
	// The transform is applied globally, which inside a template means relative to the prefab root.
	if (Parent && IsVersePrefabTemplate(Parent))
	{
		const TNotNull<verse::entity*> NewTemplateEntity = UE::SceneGraphAPI::CreateEntity(
			TNotNull<verse::entity*>(Parent), VerseEntityClass, FName(*Name));
		UE::SceneGraphAPI::SetGlobalFTransform(NewTemplateEntity, Transform);
		return MakeEntityInfo(NewTemplateEntity);
	}

	UE::SceneGraphUtil::FCreateEntityParams Params = Parent
		? UE::SceneGraphUtil::FCreateEntityParams(TNotNull<verse::entity*>(Parent), VerseEntityClass)
		: UE::SceneGraphUtil::FCreateEntityParams(Level, VerseEntityClass);
	// The engine applies the initial transform relative to the parent, so convert it as SetGlobalFTransform does.
	const FTransform InitialTransform = Parent
		? Transform.GetRelativeTransform(UE::SceneGraphAPI::GetGlobalFTransform(TNotNull<const verse::entity*>(Parent)))
		: Transform;
	Params.SetInitialTransform(InitialTransform).SetEntityName(FName(*Name));

	// SceneGraphUtil::CreateEntity returns a guaranteed-non-null handle; carry the TNotNull through.
	const TNotNull<verse::entity*> NewEntity = UE::SceneGraphUtil::CreateEntity(Params);
	return MakeEntityInfo(NewEntity);
}

FSceneGraphEntityComponentInfo USceneGraphEditorSubsystem::AddComponent(UBaseEntity* Entity, TSubclassOf<UBaseComponent> ComponentClass)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphEntityComponentInfo Out;

	verse::entity* VerseEntity = ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return Out;
	}
	const TSubclassOf<verse::component> VerseComponentClass = ResolveClass<verse::component>(ComponentClass.Get(), TEXT("component"), EClassUse::New);
	if (!VerseComponentClass)
	{
		return Out;
	}

	// Components are one-per-type: report the existing one rather than silently returning a
	// duplicate. (Probe only after the class is validated non-null: GetComponentByType
	// check()-crashes on a null class.)
	if (verse::component* Existing = VerseEntity->GetComponentByType(VerseComponentClass))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("A component of class '%s' already exists at '%s'."), *ComponentClass->GetPathName(), *Existing->GetPathName()));
		return Out;
	}

	FScopedTransaction Transaction(LOCTEXT("AddComponent", "Add Component"));
	verse::component* NewComponent =
		UE::SceneGraphAPI::GetOrCreateComponentByType(TNotNull<verse::entity*>(VerseEntity), VerseComponentClass);
	if (!NewComponent)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Could not attach component '%s'."), *ComponentClass->GetPathName()));
		return Out;
	}

	return MakeComponentInfo(NewComponent);
}

void USceneGraphEditorSubsystem::DeleteEntity(UBaseEntity* Entity)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	verse::entity* VerseEntity = ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return;
	}

	// Refuse what the editor refuses: UEntityElementWorldInterface::CanDeleteElement rejects every
	// level_entity, nested or not, so match it rather than only catching the level's own root. The other
	// two arms cover roots it leaves to us that DestroyEntity does not guard: an ALevelEntity whose root
	// is some other type, and the parentless world simulation_entity, which owns no ALevelEntity. Neither
	// is reachable in a bare editor world, so neither has a spec. A root the engine does not own
	// (a placed simulation prefab) falls through.
	ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(VerseEntity);
	if (IsEngineOwnedRoot(VerseEntity))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is a root entity the engine created and owns; it cannot be deleted."),
			*VerseEntity->GetPathName()));
		return;
	}

	// A prefab's template root is the generated class's default object, and it is what the prefab's
	// contents hang off, so deleting it would gut the asset. IsRootEntity() is false for it (that is only
	// level_entity / simulation_entity), so the check above does not cover this case.
	if (VerseEntity->HasAnyFlags(RF_ClassDefaultObject))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot delete '%s': it is a prefab's root entity. Delete the prefab asset instead."),
			*VerseEntity->GetPathName()));
		return;
	}

	// A prefab instance's inherited descendant is defined by the prefab archetype (a non-CDO), not the
	// level, and the editor forbids editing/deleting these individually (mirrors CanRenameEntity's
	// archetype check). The instance root itself has the class CDO as its archetype, so it stays deletable.
	if (IsInheritedPrefabMember(VerseEntity))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Entity '%s' belongs to a prefab instance and can't be deleted on its own; delete the prefab-instance root instead."),
			*VerseEntity->GetPathName()));
		return;
	}

	// A template has no level entity actor to destroy through; detach it from its owning entity instead.
	// The archetype check above still refuses an inherited member, which a parent prefab defines and
	// which cannot be removed here.
	if (IsVersePrefabTemplate(VerseEntity))
	{
		verse::entity* TemplateParent = VerseEntity->GetParentNative();
		if (!TemplateParent)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Entity '%s' has no parent entity to be removed from."), *VerseEntity->GetPathName()));
			return;
		}

		FScopedTransaction Transaction(LOCTEXT("DeleteEntity", "Delete Entity"));
		if (!UE::SceneGraphAPI::RemoveOwnedEntity(
			TNotNull<verse::entity*>(TemplateParent), TNotNull<verse::entity*>(VerseEntity)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Failed to delete entity '%s'."), *VerseEntity->GetPathName()));
		}
		return;
	}

	if (!LevelEntityActor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Entity '%s' is not in a level with a LevelEntity actor."), *VerseEntity->GetPathName()));
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("DeleteEntity", "Delete Entity"));
	// Cascades to child entities and all components; Entity is invalid after this.
	LevelEntityActor->DestroyEntity(VerseEntity, LevelEntityActor->GetEntityProxyFromEntity(VerseEntity));
}

void USceneGraphEditorSubsystem::RemoveComponent(UBaseEntity* Entity, TSubclassOf<UBaseComponent> ComponentClass)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	verse::entity* VerseEntity = ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return;
	}
	const TSubclassOf<verse::component> VerseComponentClass = ResolveClass<verse::component>(ComponentClass.Get(), TEXT("component"), EClassUse::Existing);
	if (!VerseComponentClass)
	{
		return;
	}

	// Resolve the instance to remove (validated class keeps GetComponentByType crash-free).
	verse::component* Component = VerseEntity->GetComponentByType(VerseComponentClass);
	if (!Component)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Entity '%s' has no component of class '%s'."), *VerseEntity->GetPathName(), *ComponentClass->GetPathName()));
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("RemoveComponent", "Remove Component"));
	// Notification-aware removal (marks the component garbage); plain RemoveComponent would not.
	if (!UE::SceneGraphAPI::DestroyComponent(TNotNull<verse::entity*>(VerseEntity), TNotNull<verse::component*>(Component)))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to remove component '%s'."), *ComponentClass->GetPathName()));
	}
}

FTransform USceneGraphEditorSubsystem::GetEntityTransform(UBaseEntity* Entity) const
{
	verse::entity* VerseEntity = UE::SceneGraphEditorSubsystem::Private::ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return FTransform::Identity;
	}
	return UE::SceneGraphAPI::GetGlobalFTransform(TNotNull<const verse::entity*>(VerseEntity));
}

FSceneGraphEntityBounds USceneGraphEditorSubsystem::GetEntityBounds(UBaseEntity* Entity, bool bIncludeDescendants,
	bool bIncludeTransformLocations) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphEntityBounds Out;
	verse::entity* VerseEntity = ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return Out;
	}

	UE::SceneGraphUtil::FGetEntityBoundsOptions Options;
	Options.bIncludeOwnedEntities = bIncludeDescendants;
	Options.bIncludeTransformComponents = bIncludeTransformLocations;
	FBoxSphereBounds Bounds(ForceInitToZero);
	if (!UE::SceneGraphUtil::GetEntityBounds(TNotNull<const verse::entity*>(VerseEntity), Bounds, Options))
	{
		return Out;
	}

	const FBox Box = Bounds.GetBox();
	Out.bHasBounds = true;
	Out.Min = Box.Min;
	Out.Max = Box.Max;
	Out.Center = Bounds.Origin;
	Out.Extent = Bounds.BoxExtent;
	return Out;
}

void USceneGraphEditorSubsystem::SetEntityTransform(UBaseEntity* Entity, const FTransform& Transform)
{
	verse::entity* VerseEntity = UE::SceneGraphEditorSubsystem::Private::ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return;
	}

	FScopedTransaction Transaction(LOCTEXT("SetEntityTransform", "Set Entity Transform"));
	// Obtains-or-creates the transform component, converts world to local, notifies, propagates to children.
	UE::SceneGraphAPI::SetGlobalFTransform(TNotNull<verse::entity*>(VerseEntity), Transform);
}

FSceneGraphEntityInfo USceneGraphEditorSubsystem::ReparentEntity(UBaseEntity* Entity, UBaseEntity* NewParent)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphEntityInfo Out;

	verse::entity* VerseEntity = ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return Out;
	}

	// The three populations DeleteEntity also refuses. The outliner never offers these rows at all.
	if (IsEngineOwnedRoot(VerseEntity))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is a root entity the engine created and owns; it cannot be moved."),
			*VerseEntity->GetPathName()));
		return Out;
	}
	if (VerseEntity->HasAnyFlags(RF_ClassDefaultObject))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot move '%s': it is a prefab's root entity."), *VerseEntity->GetPathName()));
		return Out;
	}
	if (IsInheritedPrefabMember(VerseEntity))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Entity '%s' belongs to a prefab instance and can't be moved on its own; move the prefab-instance root instead."),
			*VerseEntity->GetPathName()));
		return Out;
	}

	// An omitted parent means the hierarchy top, as the outliner resolves a drop on empty space.
	verse::entity* Target = nullptr;
	if (NewParent)
	{
		Target = ResolveEditableEntity(NewParent);
		if (!Target)
		{
			return Out;
		}
	}
	else
	{
		Target = GetHierarchyRoot(VerseEntity);
		if (!Target)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Entity '%s' has no root entity to be moved to."), *VerseEntity->GetPathName()));
			return Out;
		}
	}

	// Entities in two different worlds cannot own each other. Both sides of a move within one prefab
	// template report the same world, whichever it is, so it passes.
	if (Target->GetWorld() != VerseEntity->GetWorld())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot move '%s' under '%s': they belong to different worlds."),
			*VerseEntity->GetPathName(), *Target->GetPathName()));
		return Out;
	}

	// While a prefab is open for edit in place, the editor accepts only targets inside that prefab.
	FText Error;
	if (!UEntityPrefabEditorMode::IsValidEditInPlaceDropTarget(TNotNull<const verse::entity*>(Target), &Error))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot move '%s' under '%s': %s"),
			*VerseEntity->GetPathName(), *Target->GetPathName(), *Error.ToString()));
		return Out;
	}

	// Refused rather than reported as success, as the outliner refuses the same drop.
	verse::entity* OldParent = VerseEntity->GetParentNative();
	if (Target == OldParent)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Entity '%s' is already a child of '%s'."),
			*VerseEntity->GetPathName(), *Target->GetPathName()));
		return Out;
	}
	if (!OldParent)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Entity '%s' has no parent entity to be moved from."), *VerseEntity->GetPathName()));
		return Out;
	}

	if (!UE::SceneGraphUtil::CanParent(
		TNotNull<const verse::entity*>(Target), TNotNull<const verse::entity*>(VerseEntity), &Error))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot move '%s' under '%s': %s"),
			*VerseEntity->GetPathName(), *Target->GetPathName(), *Error.ToString()));
		return Out;
	}

	FScopedTransaction Transaction(LOCTEXT("ReparentEntity", "Reparent Entity"));
	{
		// Detach explicitly before attaching: attaching alone detaches through a path that notifies
		// neither the old parent nor undo. Both calls notify only the parent given, so record the child.
		UE::SceneGraphAPI::FBatchOperationScope BatchOperationScope{ TNotNull<verse::entity*>(VerseEntity) };
		VerseEntity->Modify();

		if (!UE::SceneGraphAPI::RemoveOwnedEntity(
			TNotNull<verse::entity*>(OldParent), TNotNull<verse::entity*>(VerseEntity)))
		{
			Transaction.Cancel();
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Failed to detach entity '%s' from '%s'."),
				*VerseEntity->GetPathName(), *OldParent->GetPathName()));
			return Out;
		}
		// Put the entity back if the attach fails, rather than leave it parentless. Cancelling the
		// transaction discards the record without replaying it, so it would strand the entity instead.
		if (!UE::SceneGraphAPI::AddEntity(
			TNotNull<verse::entity*>(Target), TNotNull<verse::entity*>(VerseEntity)))
		{
			UE::SceneGraphAPI::AddEntity(
				TNotNull<verse::entity*>(OldParent), TNotNull<verse::entity*>(VerseEntity));
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Failed to move entity '%s' under '%s'."),
				*VerseEntity->GetPathName(), *Target->GetPathName()));
			return Out;
		}
	}

	return MakeEntityInfo(VerseEntity);
}

FSceneGraphEntityInfo USceneGraphEditorSubsystem::RenameEntity(UBaseEntity* Entity, const FString& NewName)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphEntityInfo Out;

	verse::entity* VerseEntity = ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return Out;
	}

	// The rename widget trims and validates before committing; a tool call does not. An empty name
	// would become a generated one, and the engine reserves "None".
	const FString TrimmedName = NewName.TrimStartAndEnd();
	if (TrimmedName.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("A new name is required."));
		return Out;
	}
	if (TrimmedName.Compare(TEXT("None"), ESearchCase::IgnoreCase) == 0)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("'None' is a reserved name and cannot be used."));
		return Out;
	}
	FText Reason;
	if (!FName::IsValidXName(TrimmedName, GetInvalidEntityNameChars(), &Reason))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is not a valid entity name: %s"), *TrimmedName, *Reason.ToString()));
		return Out;
	}

	// CanRenameEntity does not cover the engine's own roots, whose names are structural.
	if (IsEngineOwnedRoot(VerseEntity))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is a root entity the engine created and owns; it cannot be renamed."),
			*VerseEntity->GetPathName()));
		return Out;
	}

	// CanRenameEntity reports no reason, so name what it refuses; the last arm catches later additions.
	if (!UE::SceneGraphUtil::CanRenameEntity(TNotNull<const verse::entity*>(VerseEntity)))
	{
		if (VerseEntity->HasAnyFlags(RF_ClassDefaultObject))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Cannot rename '%s': it is a prefab's root entity. Rename the prefab asset instead."),
				*VerseEntity->GetPathName()));
		}
		else if (IsInheritedPrefabMember(VerseEntity))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Entity '%s' belongs to a prefab instance and can't be renamed on its own; rename it in the prefab asset instead."),
				*VerseEntity->GetPathName()));
		}
		else
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Entity '%s' cannot be renamed."), *VerseEntity->GetPathName()));
		}
		return Out;
	}

	// The outliner edits only the part before the uniquifying suffix, so re-append the existing suffix.
	FString FullNewName = TrimmedName;
	const FName CurrentName = VerseEntity->GetFName();
	UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult SplitName;
	if (UE::EntityNameHelpers::IsUniversallyUniqueObjectName(CurrentName, &SplitName))
	{
		const FString CurrentLabel = CurrentName.ToString();
		FullNewName += CurrentLabel.RightChop(SplitName.SuffixIndex);
	}

	// Checked after the suffix is appended, which is what carries an otherwise legal name over the
	// limit. An over-long name asserts inside FName, and a dry run misses it: lookup has no limit.
	if (FullNewName.Len() >= NAME_SIZE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("An entity name must be shorter than %d characters, including its uniquifying suffix."),
			NAME_SIZE));
		return Out;
	}

	// Opens its own transaction, so this tool does not; a dry run rejects a name already taken.
	if (!UE::SceneGraphUtil::RenameEntity(TNotNull<verse::entity*>(VerseEntity), FullNewName))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Entity '%s' could not be renamed to '%s'; the name may already be in use alongside it."),
			*VerseEntity->GetPathName(), *FullNewName));
		return Out;
	}

	return MakeEntityInfo(VerseEntity);
}

FSceneGraphPrefabInfo USceneGraphEditorSubsystem::CreatePrefab(
	const FString& FolderPath, const FString& AssetName, TSubclassOf<UBaseEntity> ParentClass)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphPrefabInfo Out;
	if (!ValidateNoPlaySession())
	{
		return Out;
	}
	const TSubclassOf<verse::entity> BaseClass = ResolvePrefabParentClass(ParentClass);
	if (!BaseClass)
	{
		return Out;
	}
	const FString PackageName = MakeNewPrefabPackageName(FolderPath, AssetName);
	if (PackageName.IsEmpty())
	{
		return Out;
	}

	// Not transacted: creating the asset compiles the new class, and an undone compile leaves the class
	// invalid, so the engine's own prefab creation path transacts only the scene-side swap.
	UEntityPrefab* Prefab = UE::SceneGraphUtil::CreatePrefabOfType(BaseClass, AssetName, PackageName);
	if (!Prefab || !Prefab->GeneratedClass)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to create a prefab at '%s'."), *PackageName));
		return Out;
	}
	return MakePrefabInfo(Prefab);
}

FSceneGraphPrefabConversion USceneGraphEditorSubsystem::CreatePrefabFromEntities(
	const TArray<UBaseEntity*>& Entities, const FString& FolderPath, const FString& AssetName)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphPrefabConversion Out;
	if (!ValidateNoPlaySession())
	{
		return Out;
	}
	if (Entities.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No entities were provided."));
		return Out;
	}

	TArray<TNotNull<verse::entity*>> VerseEntities;
	VerseEntities.Reserve(Entities.Num());
	for (UBaseEntity* Entity : Entities)
	{
		verse::entity* VerseEntity = ResolveEntity(Entity);
		if (!VerseEntity)
		{
			return Out;
		}
		VerseEntities.Emplace(VerseEntity);
	}

	// The entities are grouped under a new parent before being converted, so the grouping has to be
	// possible too. It is checked first because it is the only one of the two that explains itself.
	FText Reason;
	if (!UE::SceneGraphUtil::CanGroupEntities(VerseEntities, &Reason)
		|| !UE::SceneGraphUtil::CanCreatePrefabFromEntities(VerseEntities))
	{
		UKismetSystemLibrary::RaiseScriptError(Reason.IsEmpty()
			? TEXT("A prefab can't be created from these entities.")
			: FString::Printf(TEXT("A prefab can't be created from these entities: %s"), *Reason.ToString()));
		return Out;
	}

	const FString PackageName = MakeNewPrefabPackageName(FolderPath, AssetName);
	if (PackageName.IsEmpty())
	{
		return Out;
	}

	UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(AssetName, PackageName);
	if (!Prefab)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to create a prefab at '%s'."), *PackageName));
		return Out;
	}

	// Moves the entities into the prefab and swaps an instance in for them; opens its own transaction
	// for the scene-side swap only.
	verse::entity* Instance = UE::SceneGraphUtil::CreatePrefabFromEntities(VerseEntities, Prefab);
	if (!Instance)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Created the prefab '%s' but failed to move the entities into it."), *PackageName));
		return Out;
	}
	if (!Prefab->GeneratedClass)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("The prefab '%s' has no generated class after conversion."), *PackageName));
		return Out;
	}
	Out.Prefab = MakePrefabInfo(Prefab);
	Out.Instance = MakeEntityInfo(Instance);
	return Out;
}

FSceneGraphPrefabList USceneGraphEditorSubsystem::ListPrefabs(const FString& NameFilter, int32 MaxResults) const
{
	using namespace UE::SceneGraphInspection;

	FSceneGraphPrefabList Result;
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	if (Registry.IsLoadingAssets())
	{
		Result.CoverageGaps.AddUnique(ESceneGraphCoverageGap::AssetRegistryLoading);
	}
	TArray<FAssetData> Assets;
	Registry.GetAssets(MakePrefabFilter(), Assets);
	Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.GetObjectPathString() < B.GetObjectPathString(); });
	for (const FAssetData& Asset : Assets)
	{
		const FString AssetName = Asset.AssetName.ToString();
		if (!NameFilter.IsEmpty() && !AssetName.Contains(NameFilter, ESearchCase::IgnoreCase))
		{
			continue;
		}
		++Result.NumMatchingPrefabs;
		if (MaxResults >= 0 && Result.Prefabs.Num() >= MaxResults)
		{
			continue;
		}
		FSceneGraphPrefabSummary& Summary = Result.Prefabs.AddDefaulted_GetRef();
		Summary.PrefabPath = Asset.GetSoftObjectPath();
		Summary.Name = AssetName;
		Summary.PackageName = Asset.PackageName.ToString();
		FString ParentClassPath;
		ReadParentClassTag(Asset, ParentClassPath, Summary.bDerivesFromPrefab);
		if (ParentClassPath.IsEmpty())
		{
			Result.CoverageGaps.AddUnique(ESceneGraphCoverageGap::MissingParentMetadata);
		}
		Summary.ParentClassPath = FSoftClassPath(ParentClassPath);
	}
	return Result;
}

FSceneGraphPrefabInfo USceneGraphEditorSubsystem::GetPrefab(UEntityPrefab* Prefab) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	UEntityPrefab* Resolved = ResolvePrefab(Prefab);
	return Resolved ? MakePrefabInfo(Resolved) : FSceneGraphPrefabInfo();
}

FSceneGraphPrefabInfo USceneGraphEditorSubsystem::GetPrefabForEntity(UBaseEntity* Entity) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphPrefabInfo Out;
	verse::entity* VerseEntity = ResolveEntity(Entity);
	if (!VerseEntity)
	{
		return Out;
	}

	// bSearchNested walks the archetype chain, which is what reaches the owning prefab from an
	// inherited descendant or from an entity inside another prefab's contents; without it only a
	// prefab's own root resolves.
	UEntityPrefab* Prefab = UE::SceneGraphUtil::GetPrefab(
		TNotNull<const verse::entity*>(VerseEntity), /*bSearchNested=*/ true);
	if (!Prefab)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Entity '%s' does not come from a prefab."), *VerseEntity->GetPathName()));
		return Out;
	}
	UEntityPrefab* Resolved = ResolvePrefab(Prefab);
	return Resolved ? MakePrefabInfo(Resolved) : Out;
}

FSceneGraphPrefabDescription USceneGraphEditorSubsystem::DescribePrefab(UEntityPrefab* Prefab, int32 MaxDepth, int32 MaxEntities,
	bool bIncludeOverrides, bool bDescendIntoNestedInstances, bool bIncludeProperties, bool bIncludeSubobjects) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;
	using namespace UE::SceneGraphInspection;

	FSceneGraphPrefabDescription Description;

	UEntityPrefab* Resolved = ResolvePrefab(Prefab);
	verse::entity* RootEntity = Resolved ? Resolved->GeneratedClass->GetDefaultObject<verse::entity>() : nullptr;
	if (RootEntity == nullptr)
	{
		if (Resolved)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("\"%s\" has no entity default object; it may need compiling."), *Resolved->GetPathName()));
		}
		return Description;
	}

	const UPackage* PrefabPackage = Resolved->GetPackage();

	Description.Prefab = MakePrefabInfo(Resolved);
	Description.PackageName = GetNameSafe(PrefabPackage);
	Description.AccessSpecifier = GetAccessSpecifierString(Resolved);

	TSet<const UEntityPrefab*> ChainSet;
	BuildParentChain(Resolved, Description.ParentChain, ChainSet);
	ReadPrefabVerseData(Resolved, IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(Resolved), true), Description);

	// The expanded count ignores the walk's limits on purpose: it is the size of the thing, whatever slice of it the
	// caller asked to see
	VisitEntitySubtree(RootEntity, Description.CoverageGaps, [&Description](verse::entity*) { ++Description.NumEntitiesExpanded; });

	const FWalkOptions Options = MakeWalkOptions(MaxDepth, MaxEntities, bIncludeOverrides, bDescendIntoNestedInstances, bIncludeProperties, bIncludeSubobjects, /*bWorld=*/ false);

	FWalkCounters Counters;
	WalkEntityTree(RootEntity, Resolved, ChainSet, PrefabPackage, Options, Description.Entities, Counters);
	EmitClassCounts(Counters, Description.ObjectClassCounts, Description.NumObjectsTotal);

	Description.NumEntitiesReturned = Description.Entities.Num();
	Description.bTruncated = Counters.bTruncated;
	AppendCoverageGaps(Description.CoverageGaps, Counters.CoverageGaps);
	Description.NumAuthoredHere = Counters.NumAuthoredHere;
	Description.NumInheritedFromBase = Counters.NumInheritedFromBase;
	Description.NumNestedPrefabInstanceRoots = Counters.NumPrefabInstanceRoots;
	Description.NumOverriddenProperties = Counters.NumOverriddenProperties;
	Description.NumEntitiesInExternalPackages = Counters.NumEntitiesInExternalPackages;

	LintPrefabDescription(Resolved, Description);

	return Description;
}

void USceneGraphEditorSubsystem::ApplyPrefabEdits(UEntityPrefab* Prefab)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	if (!ValidateNoPlaySession())
	{
		return;
	}

	// The handle alone: a prefab with no generated class is what recompiling is for.
	UEntityPrefab* Resolved = ResolvePrefabHandle(Prefab);
	if (!Resolved)
	{
		return;
	}

	// FKismetEditorUtilities::CompileBlueprint forwards to this same bridge call. Checked before
	// dirtying, so a refusal changes nothing.
	IBlueprintEditorBridge* BlueprintEditorBridge = GetBlueprintEditorBridge();
	if (BlueprintEditorBridge == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The Blueprint editor is not loaded, so the prefab cannot be compiled."));
		return;
	}

	// Not transacted: an undone compile leaves the class invalid, which is why the engine's own prefab
	// paths keep the compile outside their transactions. SkipSave leaves saving to the caller, as they do.
	Resolved->MarkPackageDirty();
	BlueprintEditorBridge->CompileSynchronously(Resolved, EBlueprintCompileOptions::SkipSave, nullptr);

	// The compile reports through editor UI a tool call cannot see, so read the outcome off the asset.
	if (Resolved->Status == BS_Error || !Resolved->GeneratedClass)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Prefab '%s' failed to compile, so its placed instances were not updated."),
			*Resolved->GetPathName()));
	}
}

void USceneGraphEditorSubsystem::ResetPrefabInstance(UBaseEntity* Entity)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	if (!ValidateNoPlaySession())
	{
		return;
	}
	verse::entity* Instance = ResolvePlacedPrefabInstance(Entity);
	if (!Instance)
	{
		return;
	}

	// ResetEntity does not transact; the editor's own Reset Prefab action wraps it the same way.
	FScopedTransaction Transaction(LOCTEXT("ResetPrefabInstance", "Reset Prefab Instance"));
	if (!UE::SceneGraphEditorUtil::ResetEntity(Instance, /*bExcludeDescendants=*/ false))
	{
		Transaction.Cancel();
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to reset the prefab instance '%s'."), *Instance->GetPathName()));
	}
}

FSceneGraphEntityInfo USceneGraphEditorSubsystem::BreakPrefabInstance(UBaseEntity* Entity)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphEntityInfo Out;
	if (!ValidateNoPlaySession())
	{
		return Out;
	}
	verse::entity* Instance = ResolvePlacedPrefabInstance(Entity);
	if (!Instance)
	{
		return Out;
	}
	// BreakPrefab recreates the entity under a new class, so the path is read while it is still valid.
	const FString InstancePath = Instance->GetPathName();

	// BreakPrefab does not transact; the editor's own Break Prefab action wraps it the same way.
	FScopedTransaction Transaction(LOCTEXT("BreakPrefabInstance", "Break Prefab Instance"));
	verse::entity* Broken = UE::SceneGraphEditorUtil::BreakPrefab(Instance);
	if (!Broken)
	{
		Transaction.Cancel();
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to detach the prefab instance '%s' from its prefab."), *InstancePath));
		return Out;
	}

	// Reported like any other entity this API hands back, so a broken-off instance is interchangeable
	// with the rest. The class differs from the passed entity's: it is now the plain base.
	return MakeEntityInfo(Broken);
}

FSceneGraphEntityInfo USceneGraphEditorSubsystem::ReplaceEntity(UBaseEntity* Entity, TSubclassOf<UBaseEntity> NewClass)
{
	using namespace UE::SceneGraphEditorSubsystem::Private;

	FSceneGraphEntityInfo Out;
	verse::entity* VerseEntity = ResolveEditableEntity(Entity);
	if (!VerseEntity)
	{
		return Out;
	}
	const TSubclassOf<verse::entity> VerseEntityClass = ResolveClass<verse::entity>(NewClass.Get(), TEXT("entity"), EClassUse::New);
	if (!VerseEntityClass)
	{
		return Out;
	}

	// A replacement destroys the entity first, so it refuses exactly what DeleteEntity refuses.
	if (IsEngineOwnedRoot(VerseEntity))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is a root entity the engine created and owns; it cannot be replaced."), *VerseEntity->GetPathName()));
		return Out;
	}
	if (VerseEntity->HasAnyFlags(RF_ClassDefaultObject))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot replace '%s': it is a prefab's root entity."), *VerseEntity->GetPathName()));
		return Out;
	}
	if (IsInheritedPrefabMember(VerseEntity))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Entity '%s' belongs to a prefab instance and can't be replaced on its own; replace the prefab-instance root instead."),
			*VerseEntity->GetPathName()));
		return Out;
	}
	// The editor's replace path destroys through the level entity actor, which a prefab's contents do not have.
	if (IsVersePrefabTemplate(VerseEntity))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is a prefab's own contents; replacing is available for entities placed in a level."), *VerseEntity->GetPathName()));
		return Out;
	}

	// ReplaceEntity destroys the entity, so the path is read while it is still valid.
	const FString EntityPath = VerseEntity->GetPathName();

	// ReplaceEntity does not transact; the editor's own Replace With Prefab action wraps it the same way.
	FScopedTransaction Transaction(LOCTEXT("ReplaceEntity", "Replace Entity"));
	const TValueOrError<TNotNull<verse::entity*>, FText> Result = UE::SceneGraphEditorUtil::ReplaceEntity(TNotNull<verse::entity*>(VerseEntity), VerseEntityClass);
	if (Result.HasError())
	{
		Transaction.Cancel();
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot replace entity '%s' with an instance of '%s': %s"), *EntityPath, *VerseEntityClass->GetPathName(), *Result.GetError().ToString()));
		return Out;
	}
	return MakeEntityInfo(Result.GetValue());
}

FSceneGraphOverrideList USceneGraphEditorSubsystem::GetPrefabOverrides(UBaseEntity* Entity, int32 MaxResults) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;
	using namespace UE::SceneGraphInspection;

	FSceneGraphOverrideList Out;
	verse::entity* Instance = ResolvePlacedPrefabInstance(Entity);
	if (!Instance)
	{
		return Out;
	}

	// Uncapped on purpose: the cap applies to the creator-facing entries kept below, not to the raw descriptors, some
	// of which are dropped as bookkeeping. The helper walks everything regardless, its count only truncates its output.
	TArray<UE::SceneGraphEditorUtil::FOverrideDesc> OverrideDescriptors;
	UE::SceneGraphEditorUtil::GetUserFacingOverrideDescriptors(Instance, OverrideDescriptors, MAX_int32);

	TArray<const FProperty*> EntryProperties;
	for (const UE::SceneGraphEditorUtil::FOverrideDesc& OverrideDescriptor : OverrideDescriptors)
	{
		if (!OverrideDescriptor.Property || !OverrideDescriptor.Object.Get())
		{
			continue;
		}
		const TOptional<ESceneGraphOverrideOperation> Operation = ToSceneGraphOverrideOperation(OverrideDescriptor.Operation);
		if (!Operation.IsSet() || IsSerializationBookkeeping(Operation.GetValue()))
		{
			continue;
		}
		++Out.NumOverrides;
		if (MaxResults >= 0 && Out.Overrides.Num() >= MaxResults)
		{
			continue;
		}
		// The descriptor names the changed property itself, a struct member included, so the entry describes that property
		// rather than the top-level one its path would start at.
		FSceneGraphOverrideEntry& Override = Out.Overrides.AddDefaulted_GetRef();
		EntryProperties.Add(OverrideDescriptor.Property);
		Override.Object = OverrideDescriptor.Object.Get();
		Override.PropertyPath = OverrideDescriptor.Property->GetName();
		Override.TopLevelProperty = Override.PropertyPath;
		Override.Operation = Operation.GetValue();
		Override.SubObject = OverrideDescriptor.SubObject.Get();
		SetTopLevelProperty(Override, *OverrideDescriptor.Property);
	}
	MarkIntermediateOverrides(Out.Overrides, EntryProperties);
	return Out;
}

FSceneGraphArchetypeReport USceneGraphEditorSubsystem::DescribeArchetypeChain(UObject* Object, int32 MaxChainDepth, bool bIncludeOverrides,
	bool bIncludeProperties) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;
	using namespace UE::SceneGraphInspection;

	FSceneGraphArchetypeReport Report;
	if (!Object)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No object was provided."));
		return Report;
	}
	if (!IsValid(Object))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Object '%s' is pending deletion or otherwise invalid."), *Object->GetPathName()));
		return Report;
	}
	if (!ValidateMaxChainDepth(MaxChainDepth))
	{
		return Report;
	}

	verse::entity* Entity = Cast<verse::entity>(Object);
	ESceneGraphArchetypeSourceRole Role = ESceneGraphArchetypeSourceRole::Entity;
	if (!Entity)
	{
		Entity = Object->GetTypedOuter<verse::entity>();
		if (Object->IsA<verse::component>())
		{
			Role = ESceneGraphArchetypeSourceRole::Component;
		}
		else
		{
			Role = Entity ? ESceneGraphArchetypeSourceRole::Subobject : ESceneGraphArchetypeSourceRole::Object;
		}
	}

	FArchetypeGraphBuilder Builder{ Report, MaxChainDepth, MaxChainDepth, bIncludeOverrides, bIncludeProperties };
	Builder.AddSource(Object, Entity, Role);
	Builder.Finish();
	return Report;
}

FSceneGraphArchetypeReport USceneGraphEditorSubsystem::DescribeArchetypeGraph(UBaseEntity* RootEntity, int32 MaxEntities, int32 MaxObjects,
	int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;
	using namespace UE::SceneGraphInspection;

	FSceneGraphArchetypeReport Report;
	if (!ValidateMaxChainDepth(MaxChainDepth))
	{
		return Report;
	}

	TArray<verse::entity*> Roots;
	if (RootEntity == nullptr)
	{
		TArray<FLevelRoot> LevelRoots;
		if (!RequireEditorLevelRoots(LevelRoots))
		{
			return Report;
		}
		for (const FLevelRoot& LevelRoot : LevelRoots)
		{
			Roots.Add(LevelRoot.Root);
		}
	}
	else
	{
		verse::entity* Selected = ResolveEntity(RootEntity);
		if (Selected == nullptr)
		{
			return Report;
		}
		FLevelRoot SelectedRoot;
		if (!IsVersePrefabTemplate(Selected) && !ResolveEditorSubtree(GatherEditorLevelRoots(), Selected, SelectedRoot))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is neither placed in a loaded level nor part of a prefab's contents."), *Selected->GetPathName()));
			return Report;
		}
		Roots.Add(Selected);
	}

	BuildArchetypeGraph(Roots, Report, MaxEntities, MaxObjects, MaxChainDepth, bIncludeComponents, bIncludeSubobjects, bIncludeOverrides, bIncludeProperties);
	return Report;
}

FSceneGraphPrefabPackingContext USceneGraphEditorSubsystem::DescribePrefabPackingContext(UEntityPrefab* Prefab, int32 MaxResults) const
{
	using namespace UE::SceneGraphEditorSubsystem::Private;
	using namespace UE::SceneGraphInspection;

	FSceneGraphPrefabPackingContext Context;
	UEntityPrefab* Resolved = ResolvePrefab(Prefab);
	if (!Resolved)
	{
		return Context;
	}
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	const FName PrefabPackageName = Resolved->GetPackage()->GetFName();
	const UClass* GeneratedClass = Resolved->GeneratedClass;
	Context.Prefab = MakePrefabInfo(Resolved);
	Context.AccessSpecifier = GetAccessSpecifierString(Resolved);
	Context.Package = DescribePackingPackage(Registry, PrefabPackageName);
	if (Registry.IsLoadingAssets())
	{
		Context.CoverageGaps.AddUnique(ESceneGraphCoverageGap::AssetRegistryLoading);
	}

	// Derived prefabs: every prefab asset's parent class tag, followed up until it reaches this prefab's class or leaves the registry.
	const FString GeneratedClassPath = GeneratedClass->GetPathName();
	TArray<FAssetData> Assets;
	Registry.GetAssets(MakePrefabFilter(), Assets);
	Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.GetObjectPathString() < B.GetObjectPathString(); });
	TArray<FString> Parents;
	TArray<bool> Inferred;
	TMap<FString, int32> ClassToAsset;
	for (const FAssetData& Asset : Assets)
	{
		FString Parent;
		bool bDerivesFromPrefab = false;
		ReadParentClassTag(Asset, Parent, bDerivesFromPrefab);
		Context.NumPrefabsMissingParentTags += Parent.IsEmpty() ? 1 : 0;
		Parents.Add(Parent);
		FString ClassPath;
		bool bInferred = false;
		ReadGeneratedClassTag(Asset, ClassPath, bInferred);
		Inferred.Add(bInferred);
		Context.NumInferredGeneratedClassPaths += bInferred ? 1 : 0;
		ClassToAsset.Add(ClassPath, Parents.Num() - 1);
	}
	if (Context.NumPrefabsMissingParentTags > 0)
	{
		Context.CoverageGaps.AddUnique(ESceneGraphCoverageGap::MissingParentMetadata);
	}
	for (int32 Index = 0; Index < Assets.Num(); ++Index)
	{
		FString Parent = Parents[Index];
		TSet<FString> Seen;
		int32 Depth = 1;
		while (!Parent.IsEmpty())
		{
			if (Seen.Contains(Parent))
			{
				Context.CoverageGaps.AddUnique(ESceneGraphCoverageGap::ParentClassCycle);
				break;
			}
			if (Parent == GeneratedClassPath)
			{
				++Context.NumDerivedPrefabs;
				if (MaxResults < 0 || Context.DerivedPrefabs.Num() < MaxResults)
				{
					FSceneGraphDerivedPrefab& Derived = Context.DerivedPrefabs.AddDefaulted_GetRef();
					Derived.PrefabPath = Assets[Index].GetSoftObjectPath();
					Derived.ParentClassPath = FSoftClassPath(Parents[Index]);
					Derived.InheritanceDepth = Depth;
					Derived.bGeneratedClassPathInferred = Inferred[Index];
					Derived.Package = DescribePackingPackage(Registry, Assets[Index].PackageName);
				}
				break;
			}
			Seen.Add(Parent);
			const int32* ParentIndex = ClassToAsset.Find(Parent);
			if (!ParentIndex)
			{
				// A native parent, /Script/ or a Verse VNI class, ends a healthy chain; a prefab class the registry does not list does not.
				if (IsPrefabGeneratedClassPath(Parent))
				{
					Context.CoverageGaps.AddUnique(ESceneGraphCoverageGap::ParentClassUnresolved);
				}
				break;
			}
			Parent = Parents[*ParentIndex];
			++Depth;
		}
	}

	TArray<FName> Referencers;
	TArray<FName> Dependencies;
	const bool bReferencersKnown = Registry.GetReferencers(PrefabPackageName, Referencers);
	const bool bDependenciesKnown = Registry.GetDependencies(PrefabPackageName, Dependencies);
	if (!bReferencersKnown || !bDependenciesKnown)
	{
		Context.CoverageGaps.AddUnique(ESceneGraphCoverageGap::PackageReferencesUnavailable);
	}
	auto DescribePackages = [&Registry, MaxResults](TArray<FName>& Packages, TArray<FSceneGraphPackingPackage>& Output, int32& OutCount)
	{
		Packages.Sort(FNameLexicalLess());
		OutCount = Packages.Num();
		for (const FName Package : Packages)
		{
			if (MaxResults >= 0 && Output.Num() >= MaxResults)
			{
				break;
			}
			Output.Add(DescribePackingPackage(Registry, Package));
		}
	};
	DescribePackages(Referencers, Context.ReferencerPackages, Context.NumReferencerPackages);
	DescribePackages(Dependencies, Context.DependencyPackages, Context.NumDependencyPackages);

	TArray<TNonNullPtr<verse::component>> Components;
	for (const FLevelRoot& LevelRoot : GatherEditorLevelRoots())
	{
		VisitEntitySubtree(LevelRoot.Root, Context.CoverageGaps, [&Context, &Registry, &Components, GeneratedClass, MaxResults](verse::entity* Entity)
		{
			if (!Entity->IsA(GeneratedClass))
			{
				return;
			}
			++Context.NumLoadedPlacements;
			if (MaxResults >= 0 && Context.LoadedPlacements.Num() >= MaxResults)
			{
				return;
			}
			FSceneGraphPackingPlacement& Placement = Context.LoadedPlacements.AddDefaulted_GetRef();
			Placement.Entity = MakeEntityInfo(Entity);
			Placement.Archetype = Entity->GetArchetype();
			Placement.bDerivedClass = Entity->GetClass() != GeneratedClass;
			Placement.bNestedInPrefab = FindEnclosingInstanceRoot(Entity) != nullptr;
			Placement.Package = DescribePackingPackage(Registry, Entity->GetPackage()->GetFName());
			CountRootOverrides(Placement, Entity);
			Components.Reset();
			Entity->GetComponents(Components);
			for (const TNonNullPtr<verse::component>& Component : Components)
			{
				CountRootOverrides(Placement, Component);
			}
		});
	}
	return Context;
}

#undef LOCTEXT_NAMESPACE
