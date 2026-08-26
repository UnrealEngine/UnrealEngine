// Copyright Epic Games, Inc. All Rights Reserved.

#include "PackedEntityPacking.h"

#include "Assets/AssetTypes.h"
#include "Engine/StaticMesh.h"
#include "Entity.h"
#include "MeshEntityComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectThreadContext.h"

// Candidate filtering/grouping/reconstruction implementation for UBaseEntity::PackedEntities (see Entity.h,
// UE::EntityPacking). This needs mesh_component (Component module) and transform_component (Entity module);
// Entity can't depend on Component (Component already depends on Entity), so this can't live in Entity.
// Currently implemented in the EntityLevel module, which already depends on both. Bound to the Entity
// module's delegates from FEntityLevelModule::StartupModule/ShutdownModule.
// @todo: candidate filtering currently has no prefab-instance awareness (see TryMakePackingCandidate) - an
// instance-edited prefab child would be packed and reconstructed with CDO-default state, silently discarding
// the edit. SceneGraphUtil's prefab-instance detection (IsPrefabInstanceRoot etc.) would be the natural way
// to exclude those, but isn't wired up yet.
namespace UE::EntityPacking
{
	namespace Private
	{
		// Packing a singleton has no benefit over leaving it as a normal owned entity.
		constexpr int32 MinGroupSize = 2;

		struct FPackingCandidate
		{
			TNotNull<verse::entity*> Child;
			verse::transform_component* TransformComponent = nullptr;
			UObject* MeshAsset = nullptr;
			FName MeshComponentName;
			FName TransformComponentName;
		};

		struct FPackKey
		{
			TSubclassOf<UBaseEntity> EntityClass;
			TObjectPtr<UObject> MeshAsset;

			friend bool operator==(const FPackKey& A, const FPackKey& B)
			{
				return A.EntityClass == B.EntityClass && A.MeshAsset == B.MeshAsset;
			}

			friend uint32 GetTypeHash(const FPackKey& Key)
			{
				return HashCombine(GetTypeHash(Key.EntityClass.Get()), GetTypeHash(Key.MeshAsset.Get()));
			}
		};

		// Source entities removed from an owner while packing it for a save, kept alive (TStrongObjectPtr)
		// until the paired PostSaveFromRoot restores them. Entries only exist between a matched Pre/Post pair.
		static TMap<TWeakObjectPtr<verse::entity>, TArray<TStrongObjectPtr<verse::entity>>> GPendingRestore;

		static TOptional<FPackingCandidate> TryMakePackingCandidate(TNotNull<verse::entity*> Child)
		{
			if (Child->GetEntityNum() != 0 || Child->GetComponentNum() != 2)
			{
				// "no child entities" and "single mesh component, single transform component" (nothing else).
				return {};
			}

			verse::mesh_component* MeshComponent = Child->GetComponentByType<verse::mesh_component>();
			verse::transform_component* TransformComponent = Child->GetComponentByType<verse::transform_component>();
			if (!MeshComponent || !TransformComponent)
			{
				return {};
			}

			UObject* MeshAsset = MeshComponent->GetUEAsset();
			if (!MeshAsset || !MeshAsset->IsA<UStaticMesh>())
			{
				// This first packed format only emulates an ISM, which is static-mesh only.
				return {};
			}

#if WITH_EDITORONLY_DATA
			if (Child->GetSaveOwnedEntitiesAsExternalFiles())
			{
				// "no external package": this flag controls whether Child's own owned entities are saved as
				// external files, which is irrelevant here since Child itself has no owned entities (checked
				// above) - re-checked defensively in case that invariant changes.
				return {};
			}
#endif

			return FPackingCandidate{ Child, TransformComponent, MeshAsset, MeshComponent->GetFName(), TransformComponent->GetFName() };
		}

		static TMap<FPackKey, TArray<FPackingCandidate>> GatherCandidateGroups(TNotNull<verse::entity*> Owner)
		{
			TArray<TNonNullPtr<verse::entity>> Children;
			Owner->GetEntities(Children);

			TMap<FPackKey, TArray<FPackingCandidate>> Groups;
			for (TNonNullPtr<verse::entity> Child : Children)
			{
				if (TOptional<FPackingCandidate> Candidate = TryMakePackingCandidate(Child.Get()))
				{
					FPackKey Key{ TSubclassOf<UBaseEntity>(Child->GetClass()), Candidate->MeshAsset };
					Groups.FindOrAdd(Key).Add(MoveTemp(*Candidate));
				}
			}
			return Groups;
		}

		// Reconstructs one instance from a packed group as a real owned child of Owner. When ValidateUnpackOnLoad
		// is enabled, UnpackEntitiesAfterLoad verifies the result of this same call afterward (see
		// ValidateReconstructedEntity) rather than building a separate disposable copy - there's no
		// scratch/throwaway path here.
		static verse::entity* SpawnReconstructedEntity(verse::entity* Owner, TSubclassOf<UBaseEntity> InEntityClass, const FPackedEntityInstance& Instance, const FString& MeshAssetPath, FName MeshComponentName, FName TransformComponentName)
		{
			UClass* EntityClass = InEntityClass.Get();
			if (!EntityClass || !EntityClass->IsChildOf(verse::entity::StaticClass()))
			{
				EntityClass = verse::entity::StaticClass();
			}

			verse::entity* NewEntity = NewObject<verse::entity>(Owner, EntityClass, Instance.Name, RF_Transactional);
			if (!NewEntity)
			{
				return nullptr;
			}

			// Use the raw RegisterComponentRaw/InitializeLocalFTransform APIs rather than
			// AddComponents(Native)/UE::SceneGraphAPI here: those go through OnPostEditChange/
			// PostEditChangeChainProperty (undo tracking, details-panel refresh, prefab override bookkeeping,
			// and even AddComponentsNative's validation/pending-operation queuing) which is pure overhead for
			// a deterministic PostLoad reconstruction - at scale (thousands of instances) that dominates cost.
			// Explicit component names (rather than NAME_None) matter beyond perf here: they preserve any
			// external reference (soft object path, FindObject by exact path) to the original component.
			verse::mesh_component* MeshComponent = NewObject<verse::mesh_component>(NewEntity, MeshComponentName, RF_Transactional);
			TNonNullPtr<verse::mesh> NewMesh = NewObject<verse::mesh>(MeshComponent, NAME_None, RF_Transactional);
			NewMesh->SetAssetPath(MeshAssetPath);
			MeshComponent->Mesh.Init(NewMesh, MeshComponent);
			NewEntity->RegisterComponentRaw(MeshComponent);

			verse::transform_component* TransformComponent = NewObject<verse::transform_component>(NewEntity, verse::transform_component::StaticClass(), TransformComponentName, RF_Transactional);
			TransformComponent->InitializeLocalFTransform(Instance.RelativeTransform);
			NewEntity->RegisterComponentRaw(TransformComponent);

			Owner->RegisterOwnedEntityRaw(NewEntity);

			auto MarkConstructedObjectAsLoaded = [](UObject* InObject)
			{
				check(InObject);
				checkf(!InObject->HasAnyFlags(RF_NeedLoad), TEXT("MarkConstructedObjectAsLoaded is for transient objects with no linker export to preload from, but '%s' already has RF_NeedLoad set."), *InObject->GetFullName());

				InObject->SetFlags(RF_WasLoaded | RF_NeedPostLoad | RF_NeedPostLoadSubobjects);
				FUObjectThreadContext::Get().GetSerializeContext()->AddLoadedObject(InObject);
			};

			MarkConstructedObjectAsLoaded(NewEntity);
			MarkConstructedObjectAsLoaded(MeshComponent);
			MarkConstructedObjectAsLoaded(TransformComponent);

			return NewEntity;
		}

		// Compares a just-reconstructed entity against the packed manifest data it was built from (the group's
		// mesh asset, the instance's relative transform, and the expected entity/component names), to verify
		// SpawnReconstructedEntity faithfully turned that data into a live entity - not just that it ran
		// without error. Deliberately does not look at any live scene entity: that would only work when
		// RemoveSourceOnPack was off, and depends on that sibling entity's own Serialize() having already run,
		// which isn't guaranteed at this point under the Zen/EDL loader. The manifest is pure data, so neither
		// concern applies here.
		static bool ValidateReconstructedEntity(TNotNull<verse::entity*> Reconstructed, const FPackedEntityInstance& Instance, UObject* ExpectedMeshAsset, FName MeshComponentName, FName TransformComponentName, FString& OutMismatchDetails)
		{
			verse::mesh_component* ReconstructedMesh = Reconstructed->GetComponentByType<verse::mesh_component>();
			verse::transform_component* ReconstructedTransformComponent = Reconstructed->GetComponentByType<verse::transform_component>();
			if (!ReconstructedMesh || !ReconstructedTransformComponent)
			{
				OutMismatchDetails = TEXT("reconstructed entity is missing its mesh/transform component");
				return false;
			}

			bool bMatches = true;

			// Names matter beyond identity here: they preserve external references (soft object paths,
			// FindObject by exact path) to the original entity/components, which is the whole reason
			// SpawnReconstructedEntity passes explicit names instead of NAME_None - verify that actually held.
			if (Reconstructed->GetFName() != Instance.Name)
			{
				OutMismatchDetails += FString::Printf(TEXT("entity name '%s' != expected name '%s'; "), *Reconstructed->GetName(), *Instance.Name.ToString());
				bMatches = false;
			}

			if (ReconstructedMesh->GetFName() != MeshComponentName)
			{
				OutMismatchDetails += FString::Printf(TEXT("mesh component name '%s' != expected name '%s'; "), *ReconstructedMesh->GetName(), *MeshComponentName.ToString());
				bMatches = false;
			}

			if (ReconstructedTransformComponent->GetFName() != TransformComponentName)
			{
				OutMismatchDetails += FString::Printf(TEXT("transform component name '%s' != expected name '%s'; "), *ReconstructedTransformComponent->GetName(), *TransformComponentName.ToString());
				bMatches = false;
			}

			UObject* ReconstructedAsset = ReconstructedMesh->GetUEAsset();
			if (ReconstructedAsset != ExpectedMeshAsset)
			{
				OutMismatchDetails += FString::Printf(TEXT("mesh '%s' != expected mesh '%s'; "), *GetNameSafe(ReconstructedAsset), *GetNameSafe(ExpectedMeshAsset));
				bMatches = false;
			}

			// GetLocalFTransformDirect(), not GetLocalFTransform(): this runs during entity::Serialize, which
			// the Zen/EDL loader can dispatch to a worker thread, not just the game thread. The component was
			// just constructed and its transform just set via InitializeLocalFTransform, so there is nothing
			// to recompute anyway - Direct returns the same cached value without the game-thread-oriented work.
			const FTransform ReconstructedTransform = ReconstructedTransformComponent->GetLocalFTransformDirect();
			if (!ReconstructedTransform.Equals(Instance.RelativeTransform, KINDA_SMALL_NUMBER))
			{
				OutMismatchDetails += FString::Printf(TEXT("transform '%s' != expected transform '%s'; "), *ReconstructedTransform.ToString(), *Instance.RelativeTransform.ToString());
				bMatches = false;
			}

			return bMatches;
		}
	} // namespace Private

	static void PackEntitiesForSave(TNotNull<verse::entity*> Owner, FObjectPreSaveRootContext ObjectSaveContext, FPackForSaveParams Params)
	{
#if WITH_EDITOR
		verse::entity* const OwnerPtr = Owner;

		if (Owner->GetSaveOwnedEntitiesAsExternalFiles())
		{
			// All owned entities are saved as external packages; nothing to inline-pack.
			return;
		}

		TMap<Private::FPackKey, TArray<Private::FPackingCandidate>> Groups = Private::GatherCandidateGroups(Owner);

		int32 NumGroups = 0;
		int32 NumPackedEntities = 0;
		int32 NumRemovedEntities = 0;

		for (TPair<Private::FPackKey, TArray<Private::FPackingCandidate>>& GroupPair : Groups)
		{
			if (GroupPair.Value.Num() < Private::MinGroupSize)
			{
				continue;
			}

			++NumGroups;
			NumPackedEntities += GroupPair.Value.Num();

			if (Params.bStatsOnly)
			{
				continue;
			}

			FPackedEntityGroup NewGroup;
			NewGroup.Mesh = TSoftObjectPtr<UObject>(GroupPair.Key.MeshAsset.Get());
			NewGroup.EntityClass = GroupPair.Key.EntityClass;
			// Components are rarely renamed, so the large majority of instances share the same component
			// names; using the first candidate's as the group's common name means only genuine outliers pay
			// for a per-instance override below.
			NewGroup.MeshComponentName = GroupPair.Value[0].MeshComponentName;
			NewGroup.TransformComponentName = GroupPair.Value[0].TransformComponentName;
			NewGroup.Instances.Reserve(GroupPair.Value.Num());

			TArray<TStrongObjectPtr<verse::entity>> EntitiesToRemove;
			for (const Private::FPackingCandidate& Candidate : GroupPair.Value)
			{
				verse::entity* const ChildPtr = Candidate.Child;

				FPackedEntityInstance& Instance = NewGroup.Instances.AddDefaulted_GetRef();
				Instance.Name = ChildPtr->GetFName();
				Instance.RelativeTransform = Candidate.TransformComponent->GetLocalFTransform();

				if (Candidate.MeshComponentName != NewGroup.MeshComponentName)
				{
					Instance.MeshComponentNameOverride = Candidate.MeshComponentName;
				}
				if (Candidate.TransformComponentName != NewGroup.TransformComponentName)
				{
					Instance.TransformComponentNameOverride = Candidate.TransformComponentName;
				}

				if (Params.bRemoveSourceEntities)
				{
					EntitiesToRemove.Add(TStrongObjectPtr<verse::entity>(ChildPtr));
				}
			}

			Owner->AddPackedEntityGroup(MoveTemp(NewGroup));

			if (!EntitiesToRemove.IsEmpty())
			{
				TArray<TNotNull<verse::entity*>> RemovalView;
				RemovalView.Reserve(EntitiesToRemove.Num());
				for (const TStrongObjectPtr<verse::entity>& EntityToRemove : EntitiesToRemove)
				{
					RemovalView.Add(EntityToRemove.Get());
				}
				Owner->RemoveEntitiesNative(RemovalView);
				NumRemovedEntities += EntitiesToRemove.Num();

				Private::GPendingRestore.FindOrAdd(OwnerPtr).Append(MoveTemp(EntitiesToRemove));
			}
		}

		UE_LOGF(LogEntity, Log, "[PackedEntities] %ls: %d group(s) / %d entities eligible for packing (%ls%ls).",
			*OwnerPtr->GetPathName(),
			NumGroups,
			NumPackedEntities,
			Params.bStatsOnly ? TEXT("stats-only, no changes applied") : TEXT("packed"),
			NumRemovedEntities > 0 ? *FString::Printf(TEXT(", %d entities removed from OwnedEntities for this save"), NumRemovedEntities) : TEXT(""));
#endif // WITH_EDITOR
	}

	static void RestoreEntitiesAfterSave(TNotNull<verse::entity*> Owner, FObjectPostSaveRootContext ObjectSaveContext)
	{
#if WITH_EDITOR
		verse::entity* const OwnerPtr = Owner;

		if (TArray<TStrongObjectPtr<verse::entity>>* Removed = Private::GPendingRestore.Find(OwnerPtr))
		{
			TArray<TNotNull<verse::entity*>> RestoreView;
			RestoreView.Reserve(Removed->Num());
			for (const TStrongObjectPtr<verse::entity>& EntityToRestore : *Removed)
			{
				if (verse::entity* Entity = EntityToRestore.Get(); IsValid(Entity))
				{
					RestoreView.Add(Entity);
				}
			}
			if (!RestoreView.IsEmpty())
			{
				Owner->AddEntitiesNative(RestoreView);
			}
			Private::GPendingRestore.Remove(OwnerPtr);
		}
#endif // WITH_EDITOR
	}

	static void UnpackEntitiesAfterLoad(TNotNull<verse::entity*> Owner, bool bValidate)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(UnpackEntitiesAfterLoad);

		verse::entity* const OwnerPtr = Owner;

		const TArray<FPackedEntityGroup>& Groups = Owner->GetPackedEntities();
		if (Groups.IsEmpty())
		{
			return;
		}

		int32 NumReconstructed = 0;
		int32 NumFailed = 0;
		int32 NumValidatedMatching = 0;
		int32 NumValidatedMismatched = 0;

		for (const FPackedEntityGroup& Group : Groups)
		{
			// SpawnReconstructedEntity itself only ever needs the mesh's soft path string, computed here
			// without resolving/loading the asset: a normal (never-packed) mesh_component doesn't eagerly
			// resolve its soft asset reference during PostLoad either - it just deserializes the path and
			// resolves lazily whenever something first queries the mesh (rendering, etc.). Also computed once
			// per group rather than per instance, since the path is invariant across every instance in the
			// group, and UVerseAssetPtr::SetAssetPath just re-parses it into a TSoftObjectPtr anyway (see
			// UVerseAssetPtr::UpdateSoftObjectPtr, which itself feeds a soft pointer's ToString() into
			// SetAssetPath) - so there's no need to resolve the mesh asset via GetPathName() at all, let alone
			// once per instance. No null/validity check either: TryMakePackingCandidate already guarantees
			// Group.Mesh is non-null for anything we ever pack, and even if it weren't, an unset mesh
			// reference isn't an error condition for a mesh_component in general.
			const FString MeshAssetPath = Group.Mesh.ToSoftObjectPath().ToString();
			UObject* ExpectedMeshAsset = bValidate ? Group.Mesh.LoadSynchronous() : nullptr;

			for (const FPackedEntityInstance& Instance : Group.Instances)
			{
				const FName MeshComponentName = Instance.MeshComponentNameOverride != NAME_None ? Instance.MeshComponentNameOverride : Group.MeshComponentName;
				const FName TransformComponentName = Instance.TransformComponentNameOverride != NAME_None ? Instance.TransformComponentNameOverride : Group.TransformComponentName;

				verse::entity* NewEntity = Private::SpawnReconstructedEntity(OwnerPtr, Group.EntityClass, Instance, MeshAssetPath, MeshComponentName, TransformComponentName);
				if (!NewEntity)
				{
					++NumFailed;
					continue;
				}
				++NumReconstructed;

				// Validates the real, just-registered entity (not a separate throwaway copy): it was built by
				// the exact same call real unpacking always makes, so there's nothing left to reconcile if a
				// mismatch is found - it's a genuine reconstruction bug, not an artifact of a parallel path.
				if (bValidate)
				{
					FString MismatchDetails;					
					if (Private::ValidateReconstructedEntity(NewEntity, Instance, ExpectedMeshAsset, MeshComponentName, TransformComponentName, MismatchDetails))
					{
						++NumValidatedMatching;
					}
					else
					{
						++NumValidatedMismatched;
						UE_LOGF(LogEntity, Warning, "[PackedEntities] %ls: reconstructed entity '%ls' does not match the packed manifest: %ls",
							*OwnerPtr->GetPathName(), *Instance.Name.ToString(), *MismatchDetails);
					}
				}
			}
		}

		if (bValidate)
		{
			UE_LOGF(LogEntity, Log, "[PackedEntities] %ls: unpacked %d instance(s) across %d group(s) - %d matching, %d mismatched%ls.",
				*OwnerPtr->GetPathName(),
				NumReconstructed,
				Groups.Num(),
				NumValidatedMatching,
				NumValidatedMismatched,
				NumFailed > 0 ? *FString::Printf(TEXT(", %d failed to reconstruct"), NumFailed) : TEXT(""));
		}
		else
		{
			UE_LOGF(LogEntity, Verbose, "[PackedEntities] %ls: unpacked %d instance(s) across %d group(s)%ls.",
				*OwnerPtr->GetPathName(),
				NumReconstructed,
				Groups.Num(),
				NumFailed > 0 ? *FString::Printf(TEXT(", %d failed"), NumFailed) : TEXT(""));
		}

		// Disk-only format: fully consumed once unpacked back into real owned entities.
		Owner->ResetPackedEntities();
	}

	void RegisterPackedEntityPacking()
	{
		GetPackEntitiesForSaveDelegate() = FPackEntitiesForSaveDelegate::CreateStatic(&PackEntitiesForSave);
		GetRestoreEntitiesAfterSaveDelegate() = FRestoreEntitiesAfterSaveDelegate::CreateStatic(&RestoreEntitiesAfterSave);
		GetUnpackEntitiesAfterLoadDelegate() = FUnpackEntitiesAfterLoadDelegate::CreateStatic(&UnpackEntitiesAfterLoad);
	}

	void UnregisterPackedEntityPacking()
	{
		GetPackEntitiesForSaveDelegate().Unbind();
		GetRestoreEntitiesAfterSaveDelegate().Unbind();
		GetUnpackEntitiesAfterLoadDelegate().Unbind();
	}
}
