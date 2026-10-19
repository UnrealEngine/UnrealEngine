// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneGraphToolset.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/BlueprintSupport.h"
#include "Component.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "GameFramework/Actor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "SceneGraph/SceneGraphInspectionUtil.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectHash.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "SceneGraphToolsetTestTypes.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SceneGraphToolset)

namespace UE::SceneGraphToolset::Private
{
	using namespace UE::SceneGraphInspection;

	/** The path form of the shared check: a loaded asset/preview/PIE entity is not an editor-scene root. */
	static bool ResolveEditorSubtree(const TArray<FLevelRoot>& Roots, const FString& Path, FLevelRoot& OutRoot)
	{
		return UE::SceneGraphInspection::ResolveEditorSubtree(Roots, FindObject<verse::entity>(nullptr, *Path), OutRoot);
	}

	/**
	 * The nearest ancestor that is a prefab instance root, or null. Guarded like the other ancestor walks here: a looping
	 * or invalid parent chain ends the search instead of hanging or dereferencing garbage.
	 */
	static const verse::entity* FindEnclosingInstanceRoot(const verse::entity* InEntity)
	{
		TSet<const verse::entity*> Seen;
		for (const verse::entity* Ancestor = InEntity ? InEntity->GetParentNative() : nullptr; IsValid(Ancestor) && !Seen.Contains(Ancestor);
			Ancestor = Ancestor->GetParentNative())
		{
			Seen.Add(Ancestor);
			if (GetGeneratingPrefab(Ancestor->GetClass()) != nullptr)
			{
				return Ancestor;
			}
		}

		return nullptr;
	}

} // namespace UE::SceneGraphToolset::Private

UEntityPrefab* USceneGraphToolset::ResolvePrefab(const FString& PrefabNameOrPath)
{
	using namespace UE::SceneGraphToolset::Private;

	if (PrefabNameOrPath.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No prefab name or path given."));
		return nullptr;
	}

	// A path loads directly. Anything else is a bare asset name to look up.
	if (PrefabNameOrPath.Contains(TEXT("/")))
	{
		UEntityPrefab* Prefab = Cast<UEntityPrefab>(FSoftObjectPath(PrefabNameOrPath).TryLoad());
		if (Prefab == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("\"%s\" did not load as an entity prefab."), *PrefabNameOrPath));
		}
		return Prefab;
	}

	if (IAssetRegistry::GetChecked().IsLoadingAssets())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Prefab name discovery is incomplete while the asset registry scans. Use an exact asset path or retry after scanning."));
		return nullptr;
	}

	TArray<FAssetData> Assets;
	IAssetRegistry::GetChecked().GetAssets(MakePrefabFilter(), Assets);

	TArray<const FAssetData*> ExactMatches;
	for (const FAssetData& Asset : Assets)
	{
		if (Asset.AssetName.ToString().Equals(PrefabNameOrPath, ESearchCase::IgnoreCase))
		{
			ExactMatches.Add(&Asset);
		}
	}

	if (ExactMatches.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("No entity prefab named \"%s\". Use ListPrefabs (SceneGraphEditorSubsystem) to search by substring."), *PrefabNameOrPath));
		return nullptr;
	}

	if (ExactMatches.Num() > 1)
	{
		// Listing the candidates lets the caller retry with a path instead of guessing which one was meant
		TArray<FString> Paths;
		for (const FAssetData* Match : ExactMatches)
		{
			Paths.Add(Match->GetObjectPathString());
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("\"%s\" is ambiguous; pass one of these paths instead: %s"), *PrefabNameOrPath, *FString::Join(Paths, TEXT(", "))));
		return nullptr;
	}

	UEntityPrefab* Prefab = Cast<UEntityPrefab>(ExactMatches[0]->GetAsset());
	if (Prefab == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("\"%s\" failed to load."), *ExactMatches[0]->GetObjectPathString()));
	}
	return Prefab;
}

FSceneGraphInstancedMeshReport USceneGraphToolset::ListInstancedMeshPopulations(const FString& NameFilter,
	const int32 MaxInstanceTransforms, int32 MaxPopulations)
{
	using namespace UE::SceneGraphToolset::Private;

	FSceneGraphInstancedMeshReport Report;
	BeginCoverage(Report.Coverage, TEXT("Loaded editor ISM/HISM populations; name filter: ") + NameFilter,
		{ TEXT("Populations"), TEXT("InstanceCounts"), TEXT("EntityProjection") });
	if (MaxInstanceTransforms != 0)
	{
		Report.Coverage.IncludedData.Add(TEXT("InstanceTransforms"));
	}
	if (!RequireGameThread(Report.Coverage, TEXT("ListInstancedMeshPopulations")))
	{
		return Report;
	}

	auto CollisionEnabledToString = [](const ECollisionEnabled::Type InCollisionEnabled) -> const TCHAR*
	{
		switch (InCollisionEnabled)
		{
		case ECollisionEnabled::NoCollision: return TEXT("NoCollision");
		case ECollisionEnabled::QueryOnly: return TEXT("QueryOnly");
		case ECollisionEnabled::PhysicsOnly: return TEXT("PhysicsOnly");
		case ECollisionEnabled::QueryAndPhysics: return TEXT("QueryAndPhysics");
		case ECollisionEnabled::ProbeOnly: return TEXT("ProbeOnly");
		case ECollisionEnabled::QueryAndProbe: return TEXT("QueryAndProbe");
		default: return TEXT("Unknown");
		}
	};

	if (GEngine == nullptr)
	{
		MarkUnavailable(Report.Coverage, TEXT("NoEditorWorld"));
		UKismetSystemLibrary::RaiseScriptError(TEXT("No engine world context is available."));
		return Report;
	}

	TSet<FString> DistinctMeshes;
	TSet<const AActor*> ReportedActors;
	bool bAnyEditorWorld = false;

	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		UWorld* World = WorldContext.World();
		if (IsValid(World) == false || World->WorldType != EWorldType::Editor)
		{
			continue;
		}

		bAnyEditorWorld = true;

		TArray<UInstancedStaticMeshComponent*> InstancedComponents;

		for (TActorIterator<AActor> ActorIt(World); ActorIt; ++ActorIt)
		{
			AActor* Actor = *ActorIt;
			if (IsValid(Actor) == false)
			{
				continue;
			}

			// Catches the hierarchical flavour too, which is what the baked crowd uses
			InstancedComponents.Reset();
			Actor->GetComponents(InstancedComponents);

			for (const UInstancedStaticMeshComponent* Component : InstancedComponents)
			{
				if (IsValid(Component) == false)
				{
					continue;
				}

				const UStaticMesh* Mesh = Component->GetStaticMesh();
				const FString MeshPath = GetPathNameSafe(Mesh);

				// One filter across everything a caller might recognise the population by: the actor label and the mesh
				// name are rarely the same word
				if (NameFilter.IsEmpty() == false)
				{
					const bool bMatches = Actor->GetActorNameOrLabel().Contains(NameFilter, ESearchCase::IgnoreCase)
						|| Actor->GetPathName().Contains(NameFilter, ESearchCase::IgnoreCase)
						|| Component->GetName().Contains(NameFilter, ESearchCase::IgnoreCase)
						|| MeshPath.Contains(NameFilter, ESearchCase::IgnoreCase);

					if (bMatches == false)
					{
						continue;
					}
				}

				if (MaxPopulations >= 0 && Report.Populations.Num() >= MaxPopulations)
				{
					Report.bTruncated = true;
					MarkIncomplete(Report.Coverage, TEXT("MaxPopulations"));
					break;
				}

				FSceneGraphInstancedMeshPopulation& Population = Report.Populations.AddDefaulted_GetRef();
				Population.ActorLabel = Actor->GetActorNameOrLabel();
				Population.ActorPath = Actor->GetPathName();
				Population.ActorClassName = GetNameSafe(Actor->GetClass());
				Population.ComponentName = Component->GetName();
				Population.ComponentPath = Component->GetPathName();
				Population.ComponentClassPath = Component->GetClass()->GetPathName();
				Population.ActorClassPath = Actor->GetClass()->GetPathName();
				Population.ComponentClassName = GetNameSafe(Component->GetClass());
				Population.StaticMesh = MeshPath;

				const ULevel* Level = Actor->GetLevel();
				const UPackage* LevelPackage = Level ? Level->GetPackage() : nullptr;
				Population.LevelPackage = GetNameSafe(LevelPackage);
				Population.bInExternalPackage = (LevelPackage != nullptr && Actor->GetPackage() != LevelPackage);

				const int32 NumMaterials = Component->GetNumMaterials();
				Population.Materials.Reserve(NumMaterials);
				for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
				{
					Population.Materials.Add(GetPathNameSafe(Component->GetMaterial(MaterialIndex)));
				}

				Population.NumCustomDataFloats = Component->NumCustomDataFloats;
				Population.NumLODs = Mesh ? Mesh->GetNumLODs() : 0;
				Population.CollisionEnabled = CollisionEnabledToString(Component->GetCollisionEnabled());
				Population.bCastShadow = Component->CastShadow;
				Population.bCastFarShadow = Component->bCastFarShadow;

				const FBoxSphereBounds Bounds = Component->Bounds;
				Population.BoundsOrigin = Bounds.Origin;
				Population.BoundsExtent = Bounds.BoxExtent;

				const int32 NumInstances = Component->GetInstanceCount();
				Population.NumInstances = NumInstances;

				// Rounded to a centimetre: the question this answers is whether instances sit on top of each other, not
				// whether two floats differ in their last bit
				TSet<FIntVector> DistinctPositions;
				DistinctPositions.Reserve(NumInstances);

				FTransform InstanceTransform;
				for (int32 InstanceIndex = 0; InstanceIndex < NumInstances; ++InstanceIndex)
				{
					if (Component->GetInstanceTransform(InstanceIndex, InstanceTransform, /*bWorldSpace*/ true) == false)
					{
						MarkIncomplete(Report.Coverage, TEXT("InstanceTransformUnavailable"));
						continue;
					}

					const FVector Location = InstanceTransform.GetTranslation();
					DistinctPositions.Add(FIntVector(FMath::RoundToInt(Location.X), FMath::RoundToInt(Location.Y), FMath::RoundToInt(Location.Z)));

					if (MaxInstanceTransforms < 0 || (MaxInstanceTransforms > 0 && Population.InstanceTransforms.Num() < MaxInstanceTransforms))
					{
						Population.InstanceTransforms.Add(InstanceTransform);
					}
				}

				Population.NumDistinctPositions = DistinctPositions.Num();
				Population.bInstanceTransformsTruncated = (MaxInstanceTransforms > 0 && NumInstances > MaxInstanceTransforms);
				if (Population.bInstanceTransformsTruncated)
				{
					MarkIncomplete(Report.Coverage, TEXT("MaxInstanceTransforms"));
				}

				Report.NumComponents++;
				Report.NumInstances += NumInstances;
				ReportedActors.Add(Actor);
				if (MeshPath.IsEmpty() == false)
				{
					DistinctMeshes.Add(MeshPath);
				}
			}

			if (Report.bTruncated)
			{
				break;
			}
		}

		if (Report.bTruncated)
		{
			break;
		}
	}

	if (bAnyEditorWorld == false)
	{
		MarkUnavailable(Report.Coverage, TEXT("NoEditorWorld"));
		UKismetSystemLibrary::RaiseScriptError(TEXT("No level is open for editing. Open a map and retry."));
		return Report;
	}

	Report.NumActors = ReportedActors.Num();
	Report.NumDistinctMeshes = DistinctMeshes.Num();

	// The projection. Kept arithmetic and explicit rather than clever: it is meant to be argued with.
	int32 NumAssetReferences = 0;
	for (const FSceneGraphInstancedMeshPopulation& Population : Report.Populations)
	{
		NumAssetReferences += Population.NumInstances * (1 + Population.Materials.Num());
	}

	const int32 NumInstancesTotal = Report.NumInstances;
	Report.AsEntities.NumEntities = NumInstancesTotal;
	Report.AsEntities.NumTransformComponents = NumInstancesTotal;
	Report.AsEntities.NumMeshComponents = NumInstancesTotal;
	Report.AsEntities.NumReplicationComponents = NumInstancesTotal;
	Report.AsEntities.NumMeshValueSubobjects = NumInstancesTotal;
	Report.AsEntities.NumAssetReferenceSubobjects = NumAssetReferences;
	Report.AsEntities.NumObjectsTotal = Report.AsEntities.NumEntities + Report.AsEntities.NumTransformComponents + Report.AsEntities.NumMeshComponents
		+ Report.AsEntities.NumReplicationComponents + Report.AsEntities.NumMeshValueSubobjects + Report.AsEntities.NumAssetReferenceSubobjects;
	Report.AsEntities.Model =
		TEXT("One entity per instance, each carrying transform + mesh + replication components (an always-relevant replication policy), ")
		TEXT("one verse::mesh value object per mesh component, and one asset-pointer wrapper per referenced mesh and material. ")
		TEXT("Per-instance custom data is not modelled because it has no entity equivalent -- see NumCustomDataFloats for what a ")
		TEXT("translation would have to reproduce some other way.");

	return Report;
}

FSceneGraphPrefabInstances USceneGraphToolset::ListPrefabInstances(const FString& PrefabNameOrPath)
{
	using namespace UE::SceneGraphToolset::Private;

	FSceneGraphPrefabInstances Result;
	BeginCoverage(Result.Coverage, TEXT("Loaded editor placements of exact prefab: ") + PrefabNameOrPath,
		{ TEXT("Instances"), TEXT("RootOverrideState") });
	if (!RequireGameThread(Result.Coverage, TEXT("ListPrefabInstances")))
	{
		return Result;
	}

	const UEntityPrefab* Prefab = ResolvePrefab(PrefabNameOrPath);
	if (Prefab == nullptr)
	{
		MarkUnavailable(Result.Coverage, TEXT("PrefabUnavailable"));
		return Result;
	}

	TArray<FLevelRoot> Roots;
	if (!RequireEditorLevelRoots(Result.Coverage, Roots))
	{
		return Result;
	}

	TArray<TNonNullPtr<verse::component>> Components;
	for (const FLevelRoot& LevelRoot : Roots)
	{
		const FString LevelPackage = GetLevelPackageName(LevelRoot);

		// Descends through instances on purpose: a placement inside another prefab's instance costs the same as a
		// top-level one and is what bNestedInsideAnotherInstance is for
		VisitEntitySubtree(LevelRoot.Root, Result.Coverage, [&](verse::entity* Entity)
		{
			if (GetGeneratingPrefab(Entity->GetClass()) != Prefab)
			{
				return;
			}

			FSceneGraphPrefabInstance& Instance = Result.Instances.AddDefaulted_GetRef();
			Instance.EntityPath = Entity->GetPathName();
			Instance.ClassPath = Entity->GetClass()->GetPathName();
			Instance.ArchetypePath = Entity->GetArchetype() ? Entity->GetArchetype()->GetPathName() : FString();
			Instance.LevelPackage = LevelPackage;
			Instance.WorldLocation = UE::SceneGraphAPI::GetGlobalFTransform(Entity).GetTranslation();
			Instance.ParentEntityPath = GetPathNameSafe(Entity->GetParentNative());

			// Root and its components only; descendants are the instance's interior and belong to a tree walk
			TArray<FSceneGraphOverrideEntry> Entries;
			DescribeOverrides(Entity, Instance.OverriddenState, Entries);
			Components.Reset();
			Entity->GetComponents(Components);
			for (const TNonNullPtr<verse::component>& Component : Components)
			{
				if (!IsValid(Component.Get()) || Component->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
				{
					MarkIncomplete(Result.Coverage, TEXT("NotFullyLoaded"));
					continue;
				}
				FString Unused;
				DescribeOverrides(Component, Unused, Entries);
			}
			Instance.NumRootOverrides = CountLeafOverrides(Entries);

			if (const verse::entity* Enclosing = FindEnclosingInstanceRoot(Entity))
			{
				Instance.bNestedInsideAnotherInstance = true;
				Instance.EnclosingInstanceOfPrefab = GetPathNameSafe(GetGeneratingPrefab(Enclosing->GetClass()));
			}
		});
	}

	return Result;
}

namespace UE::SceneGraphToolset::Private
{
	static FString ArchetypePathOrEmpty(const UObject* Object)
	{
		return Object ? Object->GetPathName() : FString();
	}

	static int32 CountPlacementOverrides(const UObject* Object, const TArray<FSceneGraphOverrideEntry>& Overrides)
	{
		if (!Object->IsA<verse::transform_component>())
		{
			return 0;
		}
		static const FString LocalName = ::Verse::Names::VersePropToUEFName(TEXT("LocalTransformInternal")).ToString();
		static const FString GlobalName = ::Verse::Names::VersePropToUEFName(TEXT("GlobalTransformInternal")).ToString();
		int32 Count = 0;
		for (const FSceneGraphOverrideEntry& Entry : Overrides)
		{
			FString TopProperty;
			if (!Entry.PropertyPath.Split(TEXT("."), &TopProperty, nullptr))
			{
				TopProperty = Entry.PropertyPath;
			}
			Count += !Entry.bIntermediate && (TopProperty == LocalName || TopProperty == GlobalName) ? 1 : 0;
		}
		return Count;
	}

	struct FArchetypeGraphBuilder
	{
		FSceneGraphArchetypeReport& Report;
		int32 MaxObjects;
		int32 MaxChainDepth;
		bool bIncludeOverrides;
		bool bIncludeProperties;
		TMap<UObject*, int32> ObjectIds;
		TArray<UObject*> Archetypes;
		TSet<UObject*> SourceObjects;
		bool bObjectLimitReached = false;

		int32 Intern(UObject* Object)
		{
			if (const int32* Existing = ObjectIds.Find(Object))
			{
				return *Existing;
			}
			if (MaxObjects >= 0 && Report.Objects.Num() >= MaxObjects)
			{
				bObjectLimitReached = true;
				Report.bTruncated = true;
				return INDEX_NONE;
			}
			const int32 Id = Report.Objects.Num();
			ObjectIds.Add(Object, Id);
			FSceneGraphArchetypeObject& Record = Report.Objects.AddDefaulted_GetRef();
			Record.Id = Id;
			Record.ObjectPath = Object->GetPathName();
			Record.ClassPath = Object->GetClass()->GetPathName();
			Record.OuterPath = ArchetypePathOrEmpty(Object->GetOuter());
			Record.bIsClassDefaultObject = Object->HasAnyFlags(RF_ClassDefaultObject);
			Record.bIsArchetypeObject = Object->HasAnyFlags(RF_ArchetypeObject);
			Record.ClassCDOPath = ArchetypePathOrEmpty(Object->GetClass()->GetDefaultObject(false));
			if (const UEntityPrefab* Prefab = GetGeneratingPrefab(Object->GetClass()))
			{
				Record.ClassPrefabPath = Prefab->GetPathName();
			}
			// Searched through a helper rather than by walking a copy of Object in place: the null test that walk needs
			// makes the static analyzer treat Object itself as possibly null (C28182) for the rest of this function.
			if (const UObject* OwningCDO = FindOwningClassDefaultObject(Object))
			{
				Record.OwningCDOPath = OwningCDO->GetPathName();
				if (OwningCDO != Object)
				{
					Record.PathWithinCDO = Object->GetPathName(OwningCDO);
				}
				if (const UEntityPrefab* Prefab = GetGeneratingPrefab(OwningCDO->GetClass()))
				{
					Record.OwningPrefabPath = Prefab->GetPathName();
				}
			}
			const UPackage* OuterPackage = Object->GetOutermost();
			const UPackage* StoragePackage = Object->GetPackage();
			Record.OuterPackageName = ArchetypePathOrEmpty(OuterPackage);
			Record.StoragePackageName = ArchetypePathOrEmpty(StoragePackage);
			Record.bInExternalPackage = StoragePackage != OuterPackage;
			Record.bStoragePackageDirty = StoragePackage && StoragePackage->IsDirty();
			Record.bNeedsLoad = Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad);
			UObject* Archetype = nullptr;
			if (!Record.bNeedsLoad)
			{
				if (const verse::entity* Entity = Cast<verse::entity>(Object))
				{
					Record.ParentEntityPath = ArchetypePathOrEmpty(Entity->GetParentNative());
				}
				Archetype = Object->GetArchetype();
				Record.ArchetypePath = ArchetypePathOrEmpty(Archetype);
				FOverridableManager* Manager = FOverridableManager::TryGet();
				Record.bOverrideTrackingEnabled = Manager && Manager->IsEnabled(Object);
				DescribeOverrides(Object, Record.OverriddenState, Record.Overrides);
				Record.NumOverriddenProperties = CountLeafOverrides(Record.Overrides);
				Record.NumPlacementOverrides = CountPlacementOverrides(Object, Record.Overrides);
				Record.bIsTransformComponent = Object->IsA<verse::transform_component>();
				Record.ReferencedAsset = DescribeReferencedAsset(Object);
				Record.RootOverrideOperation = Record.bOverrideTrackingEnabled ? TEXT("None") : TEXT("NotTracked");
				if (Record.bOverrideTrackingEnabled)
				{
					if (const FOverriddenPropertySet* Set = Manager->GetOverriddenProperties(Object))
					{
						Record.RootOverrideOperation = OverriddenOperationToString(Set->GetRootOverriddenPropertyNode().GetOperation());
					}
				}
				if (bIncludeProperties)
				{
					DescribeProperties(Object, UObject::StaticClass(), Record.Properties);
				}
				if (!bIncludeOverrides)
				{
					Record.Overrides.Reset();
				}
			}
			else
			{
				Record.OverriddenState = TEXT("NotInspected");
			}
			Archetypes.Add(Archetype);
			return Id;
		}

		void AddSource(UObject* Object, const FString& EntityPath, const TCHAR* Role)
		{
			if (SourceObjects.Contains(Object) || bObjectLimitReached)
			{
				return;
			}
			SourceObjects.Add(Object);
			FSceneGraphArchetypeSource& Source = Report.Sources.AddDefaulted_GetRef();
			Source.ObjectPath = ArchetypePathOrEmpty(Object);
			Source.EntityPath = EntityPath;
			Source.Role = Role;
			if (!IsValid(Object))
			{
				Source.Termination = TEXT("InvalidObject");
				Report.bHasIncompleteChains = true;
				MarkIncomplete(Report.Coverage, Source.Termination);
				return;
			}
			TSet<UObject*> Seen;
			UObject* Current = Object;
			while (Current)
			{
				if (!IsValid(Current))
				{
					Source.Termination = TEXT("InvalidObject");
					break;
				}
				if (Seen.Contains(Current))
				{
					Source.Termination = TEXT("Cycle");
					break;
				}
				if (Source.Chain.Num() >= MaxChainDepth)
				{
					Source.Termination = TEXT("MaxChainDepth");
					Report.bTruncated = true;
					break;
				}
				const int32 Id = Intern(Current);
				if (Id == INDEX_NONE)
				{
					Source.Termination = TEXT("MaxObjects");
					break;
				}
				Seen.Add(Current);
				Source.Chain.Add(Id);
				++Report.Objects[Id].NumSourceChains;
				if (Report.Objects[Id].bNeedsLoad)
				{
					Source.Termination = TEXT("NotFullyLoaded");
					break;
				}
				Current = Archetypes[Id];
			}
			if (!Current)
			{
				Source.bComplete = true;
				Source.Termination = TEXT("NoArchetype");
			}
			Report.bHasIncompleteChains |= !Source.bComplete;
			if (!Source.bComplete)
			{
				MarkIncomplete(Report.Coverage, Source.Termination);
			}
		}

		void Finish()
		{
			for (int32 Id = 0; Id < Report.Objects.Num(); ++Id)
			{
				if (const int32* ArchetypeId = ObjectIds.Find(Archetypes[Id]))
				{
					Report.Objects[Id].ArchetypeId = *ArchetypeId;
				}
			}
		}
	};

	static FSceneGraphArchetypeReport BuildArchetypeGraph(TArray<FLevelRoot> Roots, FSceneGraphArchetypeReport Report, int32 MaxEntities,
		int32 MaxObjects, int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties)
	{
		Roots.Sort([](const FLevelRoot& A, const FLevelRoot& B) { return A.Root->GetPathName() < B.Root->GetPathName(); });
		TArray<verse::entity*> Pending;
		for (int32 Index = Roots.Num() - 1; Index >= 0; --Index)
		{
			Pending.Push(Roots[Index].Root);
		}
		if (MaxEntities == 0 || MaxObjects == 0)
		{
			Report.bTruncated = !Pending.IsEmpty();
			if (Report.bTruncated)
			{
				MarkIncomplete(Report.Coverage, MaxEntities == 0 ? TEXT("MaxEntities") : TEXT("MaxObjects"));
			}
			return Report;
		}
		FArchetypeGraphBuilder Builder{ Report, MaxObjects, MaxChainDepth, bIncludeOverrides, bIncludeProperties };
		TSet<verse::entity*> Seen;
		TArray<TNonNullPtr<verse::entity>> Children;
		TArray<TNonNullPtr<verse::component>> Components;
		while (!Pending.IsEmpty() && !Builder.bObjectLimitReached)
		{
			if (MaxEntities >= 0 && Report.NumEntitiesVisited >= MaxEntities)
			{
				Report.bTruncated = true;
				MarkIncomplete(Report.Coverage, TEXT("MaxEntities"));
				break;
			}
			verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
			if (!IsValid(Entity) || Seen.Contains(Entity))
			{
				Report.Warnings.Add(TEXT("Invalid entity, ownership cycle or repeated ownership; source survey stopped."));
				MarkIncomplete(Report.Coverage, TEXT("InvalidOwnership"));
				break;
			}
			Seen.Add(Entity);
			++Report.NumEntitiesVisited;
			const FString EntityPath = Entity->GetPathName();
			Builder.AddSource(Entity, EntityPath, TEXT("Entity"));
			if (Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
			{
				Report.Warnings.Add(TEXT("Entity needs load/postload; its descendants and components were not inspected: ") + EntityPath);
				continue;
			}
			if (bIncludeComponents)
			{
				Components.Reset();
				Entity->GetComponents(Components);
				for (const TNonNullPtr<verse::component>& Component : Components)
				{
					Builder.AddSource(Component, EntityPath, TEXT("Component"));
					if (Builder.bObjectLimitReached)
					{
						break;
					}
				}
			}
			if (bIncludeSubobjects)
			{
				// Enumerate direct outers iteratively. Do not descend into child entities here: they
				// have their own source records and entity limit. Components can contain other subobjects.
				TArray<UObject*> Owners = { Entity };
				while (!Owners.IsEmpty() && !Builder.bObjectLimitReached)
				{
					UObject* Owner = Owners.Pop(EAllowShrinking::No);
					TArray<UObject*> Owned;
					GetObjectsWithOuter(Owner, Owned, EGetObjectsFlags::None);
					Owned.Sort([](const UObject& A, const UObject& B) { return A.GetPathName() < B.GetPathName(); });
					for (UObject* Object : Owned)
					{
						if (!IsValid(Object))
						{
							MarkIncomplete(Report.Coverage, TEXT("InvalidObject"));
							continue;
						}
						if (Object->IsA<verse::entity>())
						{
							continue;
						}
						if (!Object->IsA<verse::component>())
						{
							Builder.AddSource(Object, EntityPath, TEXT("Subobject"));
						}
						if (!Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
						{
							Owners.Push(Object);
						}
						else
						{
							MarkIncomplete(Report.Coverage, TEXT("NotFullyLoaded"));
						}
						if (Builder.bObjectLimitReached)
						{
							break;
						}
					}
				}
			}
			Children.Reset();
			Entity->GetEntities(Children);
			for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
			{
				Pending.Push(Children[Index]);
			}
		}
		Builder.Finish();
		return Report;
	}
} // namespace UE::SceneGraphToolset::Private

FSceneGraphArchetypeReport USceneGraphToolset::GetObjectArchetypeChain(const FString& ObjectPath, int32 MaxChainDepth,
	bool bIncludeOverrides, bool bIncludeProperties)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphArchetypeReport Report;
	BeginCoverage(Report.Coverage, TEXT("Loaded object: ") + ObjectPath, { TEXT("ArchetypeChains"), TEXT("OverrideState") });
	IncludeOptionalData(Report.Coverage, bIncludeProperties, bIncludeOverrides, false);
	Report.Scope = TEXT("Loaded object: ") + ObjectPath;
	if (!IsInGameThread() || ObjectPath.IsEmpty() || MaxChainDepth < 1)
	{
		const FString Error = TEXT("GetObjectArchetypeChain requires the game thread, a nonempty full object path and positive MaxChainDepth.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Report;
	}
	UObject* Object = FindObject<UObject>(nullptr, *ObjectPath);
	if (!IsValid(Object))
	{
		const FString Error = FString::Printf(TEXT("Object is not loaded: %s"), *ObjectPath);
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Report;
	}
	const verse::entity* Entity = Cast<verse::entity>(Object);
	if (!Entity)
	{
		Entity = Object->GetTypedOuter<verse::entity>();
	}
	const TCHAR* Role = Object->IsA<verse::entity>() ? TEXT("Entity") : Object->IsA<verse::component>() ? TEXT("Component") : TEXT("Object");
	FArchetypeGraphBuilder Builder{ Report, MaxChainDepth, MaxChainDepth, bIncludeOverrides, bIncludeProperties };
	Builder.AddSource(Object, Entity ? Entity->GetPathName() : FString(), Role);
	Builder.Finish();
	return Report;
}

FSceneGraphArchetypeReport USceneGraphToolset::GetWorldArchetypeGraph(const FString& RootEntityPath, int32 MaxEntities, int32 MaxObjects,
	int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphArchetypeReport Report;
	BeginCoverage(Report.Coverage,
		RootEntityPath.IsEmpty() ? TEXT("Loaded editor Scene Graph roots; unloaded cells excluded") : TEXT("Loaded editor subtree: ") + RootEntityPath,
		{ TEXT("Entities"), TEXT("ArchetypeChains"), TEXT("OverrideState") });
	IncludeOptionalData(Report.Coverage, bIncludeProperties, bIncludeOverrides, bIncludeSubobjects);
	Report.Scope = RootEntityPath.IsEmpty()
		? TEXT("All loaded editor Scene Graph roots; unloaded cells and unrelated prefab assets excluded.")
		: TEXT("Loaded editor subtree: ") + RootEntityPath;
	if (bIncludeComponents)
	{
		Report.Coverage.IncludedData.Add(TEXT("Components"));
	}
	if (!IsInGameThread() || MaxChainDepth < 1)
	{
		const FString Error = TEXT("GetWorldArchetypeGraph requires the game thread and positive MaxChainDepth.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Report;
	}
	TArray<FLevelRoot> Roots = GatherEditorLevelRoots();
	if (!RootEntityPath.IsEmpty())
	{
		FLevelRoot Selected;
		if (!ResolveEditorSubtree(Roots, RootEntityPath, Selected))
		{
			const FString Error = TEXT("Root is not an entity in the loaded editor scene: ") + RootEntityPath;
			Report.Warnings.Add(Error);
			MarkUnavailable(Report.Coverage, TEXT("InvalidRoot"));
			UKismetSystemLibrary::RaiseScriptError(Error);
			return Report;
		}
		Roots = { Selected };
	}
	if (Roots.IsEmpty())
	{
		const FString Error = TEXT("No loaded editor Scene Graph roots. Open a map and load the relevant cells.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Report;
	}
	return BuildArchetypeGraph(MoveTemp(Roots), MoveTemp(Report), MaxEntities, MaxObjects, MaxChainDepth,
		bIncludeComponents, bIncludeSubobjects, bIncludeOverrides, bIncludeProperties);
}

FSceneGraphArchetypeReport USceneGraphToolset::GetPrefabArchetypeGraph(const FString& PrefabNameOrPath, int32 MaxEntities, int32 MaxObjects,
	int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphArchetypeReport Report;
	BeginCoverage(Report.Coverage, TEXT("Prefab CDO tree: ") + PrefabNameOrPath, { TEXT("Entities"), TEXT("ArchetypeChains"), TEXT("OverrideState") });
	IncludeOptionalData(Report.Coverage, bIncludeProperties, bIncludeOverrides, bIncludeSubobjects);
	if (bIncludeComponents)
	{
		Report.Coverage.IncludedData.Add(TEXT("Components"));
	}
	if (!IsInGameThread() || MaxChainDepth < 1)
	{
		const FString Error = TEXT("GetPrefabArchetypeGraph requires the game thread and positive MaxChainDepth.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Report;
	}
	UEntityPrefab* Prefab = ResolvePrefab(PrefabNameOrPath);
	if (!Prefab)
	{
		Report.Warnings.Add(TEXT("Candidate prefab could not be resolved."));
		MarkUnavailable(Report.Coverage, TEXT("PrefabUnavailable"));
		return Report;
	}
	Report.Scope = TEXT("Prefab CDO tree: ") + Prefab->GetPathName();
	Report.Coverage.Scope = Report.Scope;
	verse::entity* CDO = Prefab->GeneratedClass ? Prefab->GeneratedClass->GetDefaultObject<verse::entity>() : nullptr;
	if (!IsValid(CDO))
	{
		const FString Error = TEXT("Prefab has no entity CDO: ") + Prefab->GetPathName();
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Report;
	}
	return BuildArchetypeGraph({ { nullptr, CDO } }, MoveTemp(Report), MaxEntities, MaxObjects, MaxChainDepth,
		bIncludeComponents, bIncludeSubobjects, bIncludeOverrides, bIncludeProperties);
}

namespace UE::SceneGraphToolset::Private
{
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
} // namespace UE::SceneGraphToolset::Private

FSceneGraphPrefabPackingContext USceneGraphToolset::GetPrefabPackingContext(const FString& PrefabNameOrPath, int32 MaxResults)
{
	using namespace UE::SceneGraphToolset::Private;
	FSceneGraphPrefabPackingContext Report;
	BeginCoverage(Report.Coverage, TEXT("Prefab registry dependencies and loaded editor placements: ") + PrefabNameOrPath,
		{ TEXT("DerivedPrefabs"), TEXT("PackageMetadata"), TEXT("PackageReferences"), TEXT("LoadedPlacements"), TEXT("RootOverrideState") });
	if (!IsInGameThread())
	{
		const FString Error = TEXT("GetPrefabPackingContext requires the editor game thread.");
		Report.Warnings.Add(Error);
		MarkUnavailable(Report.Coverage, TEXT("InvalidRequest"));
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Report;
	}
	UEntityPrefab* Prefab = ResolvePrefab(PrefabNameOrPath);
	if (!Prefab || !Prefab->GeneratedClass)
	{
		Report.Warnings.Add(TEXT("Candidate prefab could not be resolved or has no generated class."));
		MarkUnavailable(Report.Coverage, TEXT("PrefabUnavailable"));
		return Report;
	}
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	Report.PrefabPath = Prefab->GetPathName();
	Report.CDOPath = ArchetypePathOrEmpty(Prefab->GeneratedClass->GetDefaultObject(false));
	Report.AccessSpecifier = GetAccessSpecifierString(Prefab);
	Report.Package = DescribePackingPackage(Registry, Prefab->GetPackage()->GetFName());
	Report.bRegistryStillLoading = Registry.IsLoadingAssets();
	if (Report.bRegistryStillLoading)
	{
		MarkIncomplete(Report.Coverage, TEXT("RegistryLoading"));
	}
	const FString CandidateClass = Prefab->GeneratedClass->GetPathName();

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
		Report.NumPrefabsMissingParentTags += Parent.IsEmpty() ? 1 : 0;
		Parents.Add(Parent);
		FString GeneratedClass;
		const bool bInferred = !Asset.GetTagValue(FBlueprintTags::GeneratedClassPath, GeneratedClass) || GeneratedClass.IsEmpty();
		GeneratedClass = bInferred ? Asset.GetObjectPathString() + TEXT("_C") : FPackageName::ExportTextPathToObjectPath(GeneratedClass);
		Inferred.Add(bInferred);
		Report.NumInferredGeneratedClassPaths += bInferred ? 1 : 0;
		ClassToAsset.Add(GeneratedClass, Parents.Num() - 1);
	}
	for (int32 Index = 0; Index < Assets.Num(); ++Index)
	{
		FString Parent = Parents[Index];
		TSet<FString> Seen;
		int32 Depth = 1;
		bool bCycle = false;
		while (!Parent.IsEmpty())
		{
			if (Seen.Contains(Parent))
			{
				bCycle = true;
				break;
			}
			if (Parent == CandidateClass)
			{
				if (MaxResults >= 0 && Report.DerivedPrefabs.Num() >= MaxResults)
				{
					Report.bDerivedPrefabsTruncated = true;
				}
				else
				{
					FSceneGraphDerivedPrefab& Derived = Report.DerivedPrefabs.AddDefaulted_GetRef();
					Derived.PrefabPath = Assets[Index].GetObjectPathString();
					Derived.ParentClassPath = Parents[Index];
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
				if (!Parent.StartsWith(TEXT("/Script/")))
				{
					MarkIncomplete(Report.Coverage, TEXT("ParentClassUnresolved"));
				}
				break;
			}
			Parent = Parents[*ParentIndex];
			++Depth;
		}
		// Only a walk that revisited a class is a cycle. Every healthy chain also ends with its last parent in Seen, because
		// the native root (or an unresolved parent) is added to Seen just before the lookup miss breaks the loop.
		if (bCycle)
		{
			MarkIncomplete(Report.Coverage, TEXT("ParentClassCycle"));
		}
	}

	auto DescribePackages = [&](TArray<FName>& Packages, TArray<FSceneGraphPackingPackage>& Output, bool& bTruncated)
	{
		Packages.Sort(FNameLexicalLess());
		for (FName Package : Packages)
		{
			if (MaxResults >= 0 && Output.Num() >= MaxResults)
			{
				bTruncated = true;
				break;
			}
			Output.Add(DescribePackingPackage(Registry, Package));
		}
	};
	TArray<FName> Referencers;
	TArray<FName> Dependencies;
	if (!Registry.GetReferencers(Prefab->GetPackage()->GetFName(), Referencers))
	{
		MarkIncomplete(Report.Coverage, TEXT("ReferencersUnavailable"));
	}
	if (!Registry.GetDependencies(Prefab->GetPackage()->GetFName(), Dependencies))
	{
		MarkIncomplete(Report.Coverage, TEXT("DependenciesUnavailable"));
	}
	DescribePackages(Referencers, Report.ReferencerPackages, Report.bReferencersTruncated);
	DescribePackages(Dependencies, Report.DependencyPackages, Report.bDependenciesTruncated);

	TArray<FLevelRoot> Roots = GatherEditorLevelRoots();
	Roots.Sort([](const FLevelRoot& A, const FLevelRoot& B) { return A.Root->GetPathName() < B.Root->GetPathName(); });
	TArray<verse::entity*> Pending;
	for (int32 Index = Roots.Num() - 1; Index >= 0; --Index)
	{
		Pending.Push(Roots[Index].Root);
	}
	TSet<verse::entity*> SeenEntities;
	TArray<TNonNullPtr<verse::entity>> Children;
	TArray<TNonNullPtr<verse::component>> Components;
	while (!Pending.IsEmpty())
	{
		verse::entity* Entity = Pending.Pop(EAllowShrinking::No);
		if (!IsValid(Entity) || SeenEntities.Contains(Entity) || Entity->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad))
		{
			Report.Warnings.Add(TEXT("Invalid, incompletely loaded or multiply-owned entity; loaded placement survey stopped."));
			MarkIncomplete(Report.Coverage, TEXT("InvalidOwnership"));
			Report.bLoadedPlacementsTruncated = true;
			break;
		}
		SeenEntities.Add(Entity);
		if (Entity->IsA(Prefab->GeneratedClass))
		{
			if (MaxResults >= 0 && Report.LoadedPlacements.Num() >= MaxResults)
			{
				Report.bLoadedPlacementsTruncated = true;
				break;
			}
			FSceneGraphPackingPlacement& Placement = Report.LoadedPlacements.AddDefaulted_GetRef();
			Placement.EntityPath = Entity->GetPathName();
			Placement.ClassPath = Entity->GetClass()->GetPathName();
			Placement.ArchetypePath = ArchetypePathOrEmpty(Entity->GetArchetype());
			Placement.bDerivedClass = Entity->GetClass() != Prefab->GeneratedClass;
			Placement.bNestedInPrefab = FindEnclosingInstanceRoot(Entity) != nullptr;
			Placement.Package = DescribePackingPackage(Registry, Entity->GetPackage()->GetFName());
			auto CountObject = [&](UObject* Object)
			{
				FOverridableManager* Manager = FOverridableManager::TryGet();
				if (!IsValid(Object) || Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad) || !Manager || !Manager->IsEnabled(Object))
				{
					++Placement.NumRootUntrackedObjects;
					return;
				}
				FString State;
				TArray<FSceneGraphOverrideEntry> Overrides;
				DescribeOverrides(Object, State, Overrides);
				Placement.NumRootOverrides += CountLeafOverrides(Overrides);
				Placement.NumRootPlacementOverrides += CountPlacementOverrides(Object, Overrides);
				if (const FOverriddenPropertySet* Set = Manager->GetOverriddenProperties(Object))
				{
					const EOverriddenPropertyOperation Operation = Set->GetRootOverriddenPropertyNode().GetOperation();
					Placement.NumRootWholeObjectOverrides +=
						Operation != EOverriddenPropertyOperation::None && Operation != EOverriddenPropertyOperation::Modified ? 1 : 0;
				}
			};
			CountObject(Entity);
			Components.Reset();
			Entity->GetComponents(Components);
			for (const TNonNullPtr<verse::component>& Component : Components)
			{
				CountObject(Component);
			}
		}
		Children.Reset();
		Entity->GetEntities(Children);
		for (int32 Index = Children.Num() - 1; Index >= 0; --Index)
		{
			Pending.Push(Children[Index]);
		}
	}
	if (Roots.IsEmpty())
	{
		Report.Warnings.Add(TEXT("No loaded editor Scene Graph roots; no live placement coverage."));
		MarkIncomplete(Report.Coverage, TEXT("NoSceneGraphRoots"));
	}
	Report.Warnings.Add(TEXT("Registry references are direct package dependencies; they do not prove property overrides or enumerate every ")
		TEXT("external reference. Loaded placement override counts cover roots/components only; use the archetype graph for descendants ")
		TEXT("and subobjects."));
	Report.Warnings.Add(TEXT("Packing policy is not evaluated. Package disk sizes are registry metadata; actual savings require inspecting ")
		TEXT("serialization and measuring saved/cooked output. Dirty or undiscovered packages may differ from this evidence."));
	if (Report.NumPrefabsMissingParentTags)
	{
		MarkIncomplete(Report.Coverage, TEXT("MissingParentMetadata"));
	}
	if (Report.NumInferredGeneratedClassPaths)
	{
		MarkIncomplete(Report.Coverage, TEXT("InferredGeneratedClassPaths"));
	}
	if (Report.bDerivedPrefabsTruncated)
	{
		MarkIncomplete(Report.Coverage, TEXT("MaxDerivedPrefabs"));
	}
	if (Report.bReferencersTruncated)
	{
		MarkIncomplete(Report.Coverage, TEXT("MaxReferencers"));
	}
	if (Report.bDependenciesTruncated)
	{
		MarkIncomplete(Report.Coverage, TEXT("MaxDependencies"));
	}
	if (Report.bLoadedPlacementsTruncated)
	{
		MarkIncomplete(Report.Coverage, TEXT("LoadedPlacementsIncomplete"));
	}
	return Report;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphArchetypeChainsTest,
	"AIAssistant.Toolsets.SceneGraph.ArchetypeChains",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSceneGraphArchetypeChainsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SceneGraphToolset::Private;
	// Transient fixtures only: two separate identities inherit from the same CDO.
	UObject* ObjectA = NewObject<USceneGraphToolsetTestObject>();
	UObject* ObjectB = NewObject<USceneGraphToolsetTestObject>();
	UObject* Archetype = ObjectA->GetArchetype();
	const bool bWasDirty = ObjectA->GetPackage()->IsDirty();
	FOverridableManager* Manager = FOverridableManager::TryGet();
	const bool bWasTracked = Manager && Manager->IsEnabled(ObjectA);
	FSceneGraphArchetypeReport Report;
	FArchetypeGraphBuilder Builder{ Report, 100, 64, true, false };
	Builder.AddSource(ObjectA, FString(), TEXT("Object"));
	Builder.AddSource(ObjectB, FString(), TEXT("Object"));
	Builder.Finish();
	TestEqual(TEXT("Separate instances keep separate source records"), Report.Sources.Num(), 2);
	if (TestTrue(TEXT("Both sources reach an archetype"), Report.Sources[0].Chain.Num() > 1 && Report.Sources[1].Chain.Num() > 1))
	{
		TestTrue(TEXT("Source identities are distinct"), Report.Sources[0].Chain[0] != Report.Sources[1].Chain[0]);
		TestEqual(TEXT("Exact shared archetype is emitted once"), Report.Sources[0].Chain[1], Report.Sources[1].Chain[1]);
		const int32 ArchetypeId = Report.Sources[0].Chain[1];
		TestEqual(TEXT("Archetype path is preserved"), Report.Objects[ArchetypeId].ObjectPath, Archetype->GetPathName());
		TestEqual(TEXT("Shared template records both observed dependencies"), Report.Objects[ArchetypeId].NumSourceChains, 2);
		TestTrue(TEXT("CDO is distinguished from instance"), Report.Objects[ArchetypeId].bIsClassDefaultObject);
		TestTrue(TEXT("World/transient instance has no enclosing CDO"), Report.Objects[Report.Sources[0].Chain[0]].OwningCDOPath.IsEmpty());
	}
	TestTrue(TEXT("Normal chains terminate completely"), Report.Sources[0].bComplete && Report.Sources[1].bComplete);
	TestFalse(TEXT("Normal report is not truncated"), Report.bTruncated);
	TestEqual(TEXT("Inspection preserves archetype"), ObjectA->GetArchetype(), Archetype);
	TestEqual(TEXT("Inspection preserves package dirty state"), ObjectA->GetPackage()->IsDirty(), bWasDirty);
	TestEqual(TEXT("Inspection does not enable override tracking"), Manager && Manager->IsEnabled(ObjectA), bWasTracked);

	FSceneGraphArchetypeReport DepthLimited;
	FArchetypeGraphBuilder DepthBuilder{ DepthLimited, 100, 1, false, false };
	DepthBuilder.AddSource(ObjectA, FString(), TEXT("Object"));
	DepthBuilder.Finish();
	TestEqual(TEXT("Depth includes source object"), DepthLimited.Sources[0].Chain.Num(), 1);
	TestEqual(TEXT("Depth limit is explicit"), DepthLimited.Sources[0].Termination, FString(TEXT("MaxChainDepth")));
	TestTrue(TEXT("Depth-limited chain is flagged incomplete"), DepthLimited.bTruncated && DepthLimited.bHasIncompleteChains);
	TestEqual(TEXT("Unreturned archetype identity remains visible"), DepthLimited.Objects[0].ArchetypePath, Archetype->GetPathName());
	TestEqual(TEXT("Missing record is not a fabricated ID"), DepthLimited.Objects[0].ArchetypeId, INDEX_NONE);

	FSceneGraphArchetypeReport ObjectLimited;
	FArchetypeGraphBuilder ObjectBuilder{ ObjectLimited, 1, 64, false, false };
	ObjectBuilder.AddSource(ObjectA, FString(), TEXT("Object"));
	ObjectBuilder.Finish();
	TestEqual(TEXT("Unique object cap is respected"), ObjectLimited.Objects.Num(), 1);
	TestEqual(TEXT("Object cap is explicit"), ObjectLimited.Sources[0].Termination, FString(TEXT("MaxObjects")));

	FSceneGraphArchetypeReport Cyclic;
	FArchetypeGraphBuilder CycleBuilder{ Cyclic, 100, 64, false, false };
	const int32 ObjectAId = CycleBuilder.Intern(ObjectA);
	CycleBuilder.Archetypes[ObjectAId] = ObjectA; // Simulated corrupt edge in the snapshot; never mutate the UObject.
	CycleBuilder.AddSource(ObjectA, FString(), TEXT("Object"));
	TestEqual(TEXT("Cycle detected without recursion"), Cyclic.Sources[0].Termination, FString(TEXT("Cycle")));
	TestFalse(TEXT("Cycle is not reported complete"), Cyclic.Sources[0].bComplete);

	TArray<FSceneGraphOverrideEntry> PlacementEntries;
	FSceneGraphOverrideEntry& Local = PlacementEntries.AddDefaulted_GetRef();
	Local.PropertyPath = ::Verse::Names::VersePropToUEFName(TEXT("LocalTransformInternal")).ToString() + TEXT(".Translation");
	FSceneGraphOverrideEntry& Origin = PlacementEntries.AddDefaulted_GetRef();
	Origin.PropertyPath = ::Verse::Names::VersePropToUEFName(TEXT("Origin")).ToString();
	FSceneGraphOverrideEntry& Intermediate = PlacementEntries.AddDefaulted_GetRef();
	Intermediate.PropertyPath = ::Verse::Names::VersePropToUEFName(TEXT("GlobalTransformInternal")).ToString();
	Intermediate.bIntermediate = true;
	TestEqual(TEXT("Only leaf local/global transform overrides are placement"),
		CountPlacementOverrides(verse::transform_component::StaticClass()->GetDefaultObject(), PlacementEntries), 1);
	TestEqual(TEXT("Same property spelling on another object is not placement"), CountPlacementOverrides(ObjectA, PlacementEntries), 0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSceneGraphInspectionSemanticsTest,
	"AIAssistant.Toolsets.SceneGraph.InspectionSemantics",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSceneGraphInspectionSemanticsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SceneGraphToolset::Private;

	// Native test CDO supplies the inherited public access value; all edits are on transient instances.
	USceneGraphToolsetTestObject* Object = NewObject<USceneGraphToolsetTestObject>();
	FOverridableManager& Manager = FOverridableManager::Get();
	Manager.Enable(Object);
	FOverriddenPropertySet* Set = Manager.GetOverriddenProperties(Object);
	if (!TestNotNull(TEXT("Fixture has override tracking"), Set))
	{
		return false;
	}
	Set->SetWasAdded(false);
	FSceneGraphVerseAccess StoredAccess;
	FSceneGraphFieldAccessInfo Access;
	bool bDeclaredHere = true;
	DescribeFieldAccess(Object, StoredAccess, bDeclaredHere, Access);
	TestFalse(TEXT("Presence is inherited"), bDeclaredHere);
	TestTrue(TEXT("Inherited field access resolves"), Access.bResolved);
	TestFalse(TEXT("Inherited public access is not a local edit"), Access.bHasInvalidLocalAccessOverride);
	TestEqual(TEXT("Effective inherited access"), Access.EffectiveReadAccess.Level, FString(TEXT("public")));
	TestEqual(TEXT("Declaration identity is exact"), Access.DeclaringObjectPath, Object->GetArchetype()->GetPathName());

	UE::AccessSpecifier::SetOwningFieldAccessSpecifier(Object, FVerseAccessSpecifier(EVerseAccessLevel::Private));
	DescribeFieldAccess(Object, StoredAccess, bDeclaredHere, Access);
	TestTrue(TEXT("A changed inherited access value is diagnosed"), Access.bHasInvalidLocalAccessOverride);
	TestEqual(TEXT("Ignored local access does not change effective access"), Access.EffectiveReadAccess.Level, FString(TEXT("public")));

	UE::AccessSpecifier::SetOwningFieldAccessSpecifier(Object, FVerseAccessSpecifier(EVerseAccessLevel::Public));
	Set->GetRootOverriddenPropertyNode().SetOperation(EOverriddenPropertyOperation::Replace);
	DescribeFieldAccess(Object, StoredAccess, bDeclaredHere, Access);
	TestFalse(TEXT("Whole-object replacement alone is not an access edit"), Access.bHasInvalidLocalAccessOverride);
	TArray<FSceneGraphPropertyValue> Properties;
	DescribeProperties(Object, UObject::StaticClass(), Properties);
	const FSceneGraphPropertyValue* Value = Properties.FindByPredicate(
		[](const FSceneGraphPropertyValue& Entry) { return Entry.RawName == TEXT("TestValue"); });
	if (TestNotNull(TEXT("Fixture property is inspectable"), Value))
	{
		TestTrue(TEXT("Whole-object Replace overrides a property without a child entry"), Value->bOverrideStateKnown && Value->bOverridden);
		TestEqual(TEXT("Effective operation retained"), Value->OverrideOperation, FString(TEXT("Replace")));
	}
	TestEqual(TEXT("Root replacement is inspectable"), GetRootOverrideOperation(Object), FString(TEXT("Replace")));
	Manager.Disable(Object);
	Properties.Reset();
	DescribeProperties(Object, UObject::StaticClass(), Properties);
	TestTrue(TEXT("Untracked is explicit, not a known false override"),
		!Properties.IsEmpty() && !Properties[0].bOverrideStateKnown && Properties[0].OverrideOperation == TEXT("NotTracked"));

	UEntityPrefab* Prefab = NewObject<UEntityPrefab>();
	auto Metadata = [&](const FAssetData& Data)
	{
		FSceneGraphPrefabDescription Description;
		BeginCoverage(Description.Coverage, TEXT("Metadata fixture"), { TEXT("VerseMetadata") });
		ReadPrefabVerseData(Prefab, Data, Description);
		return Description;
	};
	auto AssetWithTags = [](FAssetDataTagMap Tags)
	{
		return FAssetData(TEXT("/Temp/SceneGraphInspection"), TEXT("/Temp"), TEXT("SceneGraphInspection"),
			UEntityPrefab::StaticClass()->GetClassPathName(), MoveTemp(Tags));
	};
	const FSceneGraphPrefabDescription MissingEntry = Metadata(FAssetData());
	TestFalse(TEXT("Absent registry entry is unavailable metadata"), MissingEntry.bVerseRegistryEntryAvailable || MissingEntry.bVerseDataFromLastSave);
	const FSceneGraphPrefabDescription MissingTag = Metadata(AssetWithTags({}));
	TestTrue(TEXT("Entry without tag is not successfully read"),
		MissingTag.bVerseRegistryEntryAvailable && !MissingTag.bVerseMetadataTagAvailable && !MissingTag.bVerseDataFromLastSave);
	FAssetDataTagMap Tags;
	Tags.Add(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve(), TEXT("not a struct"));
	const FSceneGraphPrefabDescription Malformed = Metadata(AssetWithTags(Tags));
	TestTrue(TEXT("Malformed metadata stays unknown"),
		Malformed.bVerseMetadataTagAvailable && !Malformed.bVerseMetadataParsed && !Malformed.bVerseDataFromLastSave);
	TestEqual(TEXT("Malformed metadata reduces coverage"), Malformed.Coverage.Status, ESceneGraphCoverageStatus::Partial);
	Tags.FindChecked(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve()) = TEXT("(bIsConcrete=True)");
	const FSceneGraphPrefabDescription Valid = Metadata(AssetWithTags(Tags));
	TestTrue(TEXT("Valid metadata is read"), Valid.bVerseMetadataParsed && Valid.bVerseDataFromLastSave && Valid.bIsConcrete);
	TestEqual(TEXT("Valid metadata completes coverage"), Valid.Coverage.Status, ESceneGraphCoverageStatus::Complete);
	Tags.FindChecked(EntityPrefabMetaData::Name_EntityPrefabMetaDataAssetRegistryTag.Resolve()) = TEXT("(bIsConcrete=True) trailing");
	TestFalse(TEXT("Trailing garbage is not accepted as valid metadata"), Metadata(AssetWithTags(Tags)).bVerseMetadataParsed);

	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Child = NewObject<verse::entity>(Root);
	if (!TestTrue(TEXT("Fixture child is attached"), Root->AddEntitiesNative({ Child })))
	{
		return false;
	}
	verse::transform_component* Transform = NewObject<verse::transform_component>(Child);
	if (!TestTrue(TEXT("Fixture transform is attached"), Child->AddComponentsNative({ Transform })))
	{
		return false;
	}
	FWalkOptions Options;
	Options.bDescendIntoNestedInstances = true;
	Options.bIncludeProperties = true;
	Options.bIncludeSubobjects = true;
	UObject* Wrapper = NewObject<USceneGraphToolsetTestObject>(Transform);
	UObject* NestedWrapper = NewObject<USceneGraphToolsetTestObject>(Wrapper);
	TArray<FSceneGraphEntityDescription> Nodes;
	FWalkCounters Counters;
	WalkEntityTree(Root, nullptr, {}, Root->GetPackage(), Options, Nodes, Counters);
	if (TestEqual(TEXT("Complete tree contains root and child"), Nodes.Num(), 2))
	{
		TestEqual(TEXT("Entity handle is the child"), Nodes[1].Entity.Entity.Get(), static_cast<UBaseEntity*>(Child));
		TestEqual(TEXT("Actual parent retained"), Nodes[1].ParentEntity.Get(), static_cast<UBaseEntity*>(Root));
		TestFalse(TEXT("Identity defaults do not imply component presence"), Nodes[0].bHasTransformComponent);
		TestTrue(TEXT("Child has its identity transform component"), Nodes[1].bHasTransformComponent);
		TestTrue(TEXT("Local transform values are available"), Nodes[1].bHasLocalTransform);
		if (TestEqual(TEXT("Component row returned"), Nodes[1].Components.Num(), 1))
		{
			TestEqual(TEXT("Component handle is the transform"), Nodes[1].Components[0].Component.Component.Get(), static_cast<UBaseComponent*>(Transform));
			const FSceneGraphArchetypeReport Chain = USceneGraphToolset::GetObjectArchetypeChain(GetPathNameSafe(Nodes[1].Components[0].Component.Component));
			TestEqual(TEXT("Tree identity feeds the object tool"), Chain.Sources.Num(), 1);
			const TArray<FSceneGraphSubobjectInfo>& Subobjects = Nodes[1].Components[0].Subobjects;
			TestTrue(TEXT("Nested subobjects carry exact identity and outer"), Subobjects.ContainsByPredicate([&](const FSceneGraphSubobjectInfo& Info)
			{
				return Info.ObjectPath == NestedWrapper->GetPathName() && Info.OuterPath == Wrapper->GetPathName();
			}));
		}
	}
	Nodes.Reset();
	Counters = {};
	Options.MaxDepth = 0;
	WalkEntityTree(Root, nullptr, {}, Root->GetPackage(), Options, Nodes, Counters);
	TestTrue(TEXT("Depth omission is partial without a node-limit truncation"),
		Counters.Coverage.Reasons.Contains(TEXT("MaxDepth")) && !Counters.bTruncated);
	FSceneGraphPrefabDescription Partial;
	Partial.Prefab.Prefab = Prefab;
	Partial.NumEntitiesExpanded = 2;
	Partial.NumEntitiesReturned = Nodes.Num();
	Partial.Entities = Nodes;
	MergeCoverage(Partial.Coverage, Counters.Coverage);
	LintPrefabDescription(Prefab, Partial);
	TestTrue(TEXT("Depth-limited lint discloses incomplete findings"),
		Partial.Findings.ContainsByPredicate([](const FSceneGraphFinding& Finding) { return Finding.Code == TEXT("FindingsPartialDueToTruncation"); }));
	Nodes.Reset();
	Counters = {};
	Options.MaxDepth = -1;
	Options.MaxEntities = 0;
	WalkEntityTree(Root, nullptr, {}, Root->GetPackage(), Options, Nodes, Counters);
	TestTrue(TEXT("Zero node budget discloses omitted data"), Nodes.IsEmpty() && Counters.Coverage.Reasons.Contains(TEXT("MaxEntities")));

	FLevelRoot Selected;
	TestTrue(TEXT("An attached descendant belongs to the requested root"), ResolveEditorSubtree({ { nullptr, Root } }, Child->GetPathName(), Selected));
	TestFalse(TEXT("Detached entities are outside the editor roots"), ResolveEditorSubtree({}, Root->GetPathName(), Selected));
	TestFalse(TEXT("Asset CDO is not an editor root"),
		ResolveEditorSubtree({ { nullptr, Root } }, verse::entity::StaticClass()->GetDefaultObject()->GetPathName(), Selected));

	// Use the same prefab creation path as the editor factory, without saving any asset.
	UEntityPrefab* FixturePrefab = Cast<UEntityPrefab>(FKismetEditorUtilities::CreateBlueprint(verse::entity::StaticClass(),
		GetTransientPackage(),
		MakeUniqueObjectName(GetTransientPackage(), UEntityPrefab::StaticClass(), TEXT("SceneGraphInspectionPrefab")),
		BPTYPE_Normal));
	// Checked as a plain null test rather than through TestTrue so the static analyzer can see the dereferences below are safe
	UClass* FixtureClass = FixturePrefab ? FixturePrefab->GeneratedClass.Get() : nullptr;
	if (FixtureClass == nullptr)
	{
		AddError(TEXT("Transient prefab fixture did not compile."));
		return false;
	}
	verse::entity* Placement = NewObject<verse::entity>(GetTransientPackage(), FixtureClass);
	int32 Entities = 0;
	int32 Components = 0;
	int32 Instances = 0;
	TSet<const UEntityPrefab*> DistinctPrefabs;
	FSceneGraphCoverage CountCoverage;
	BeginCoverage(CountCoverage, TEXT("Selected placement"), { TEXT("Counts") });
	CountSubtree(Placement, Entities, Components, Instances, &DistinctPrefabs, CountCoverage);
	TestTrue(TEXT("A selected leaf prefab counts as one placement and one distinct prefab"), Instances == 1 && DistinctPrefabs.Num() == 1);
	verse::entity* NestedPlacement = NewObject<verse::entity>(Placement, FixtureClass);
	verse::entity* Interior = NewObject<verse::entity>(NestedPlacement);
	if (!TestTrue(TEXT("Nested fixture attached"),
		Placement->AddEntitiesNative({ NestedPlacement }) && NestedPlacement->AddEntitiesNative({ Interior })))
	{
		return false;
	}
	Entities = Components = Instances = 0;
	DistinctPrefabs.Reset();
	CountSubtree(Placement, Entities, Components, Instances, &DistinctPrefabs, CountCoverage);
	TestEqual(TEXT("Selected prefab root and nested placement both count"), Instances, 2);
	TestEqual(TEXT("Selected subtree includes its prefab in distinct count"), DistinctPrefabs.Num(), 1);
	Entities = Components = Instances = 0;
	CountSubtree(FixtureClass->GetDefaultObject<verse::entity>(), Entities, Components, Instances, nullptr, CountCoverage);
	TestEqual(TEXT("Prefab CDO itself is not a placement"), Instances, 0);
	Nodes.Reset();
	Counters = {};
	Options = {};
	Options.bWorld = true;
	WalkEntityTree(Placement, nullptr, {}, Placement->GetPackage(), Options, Nodes, Counters);
	TestTrue(TEXT("Nested contents excluded with explicit partial coverage"),
		Nodes.Num() == 2 && Counters.Coverage.Status == ESceneGraphCoverageStatus::Partial
			&& Counters.Coverage.Reasons.Contains(TEXT("NestedInstancesExcluded")));
	TestEqual(TEXT("Returned placement count includes selected root"), Counters.NumPrefabInstanceRoots, 2);
	Partial = {};
	Partial.NumEntitiesExpanded = 3;
	Partial.NumEntitiesReturned = Nodes.Num();
	Partial.Entities = Nodes;
	MergeCoverage(Partial.Coverage, Counters.Coverage);
	LintPrefabDescription(FixturePrefab, Partial);
	TestTrue(TEXT("Nested-limited lint discloses incomplete findings"),
		Partial.Findings.ContainsByPredicate([](const FSceneGraphFinding& Finding) { return Finding.Code == TEXT("FindingsPartialDueToTruncation"); }));
	FSceneGraphArchetypeReport EmptyBudget;
	BeginCoverage(EmptyBudget.Coverage, TEXT("Fixture"), { TEXT("Entities") });
	EmptyBudget = BuildArchetypeGraph({ { nullptr, Root } }, MoveTemp(EmptyBudget), 0, 10, 64, true, false, false, false);
	TestTrue(TEXT("Archetype zero budget is explicit"),
		EmptyBudget.Coverage.Status == ESceneGraphCoverageStatus::Partial && EmptyBudget.Coverage.Reasons.Contains(TEXT("MaxEntities")));
	return !HasAnyErrors();
}
#endif
