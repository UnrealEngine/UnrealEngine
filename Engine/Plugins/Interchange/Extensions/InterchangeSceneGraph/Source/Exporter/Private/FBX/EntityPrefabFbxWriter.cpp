// Copyright Epic Games, Inc. All Rights Reserved.

#include "FBX/EntityPrefabFbxWriter.h"

#include "AssetExportTask.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Exporters/Exporter.h"
#include "Logging/LogMacros.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"
#include "InterchangeMeshNode.h"
#include "InterchangeSceneNode.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#include "EntityPrefabExportLog.h"
#include "EntityPrefabNodeContainerBuilder.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityPrefabFbxWriter)

namespace UE::Interchange::Exporter
{
	namespace Private
	{
		// Rebuild a scene node's ordered material overrides from the per-mesh indexed attributes.
		// Index order and null slots are preserved (the authoritative copy the container builder stored).
		TArray<UMaterialInterface*> ResolveMaterialOverrides(const UInterchangeMeshNode* MeshNode)
		{
			TArray<UMaterialInterface*> Materials;

			FString MaterialCountString;
			int32 NumMaterials = 0;
			if (MeshNode->GetStringAttribute(PrefabExport::AttrMaterialCount, MaterialCountString))
			{
				NumMaterials = FCString::Atoi(*MaterialCountString);
			}

			Materials.Reserve(NumMaterials);
			for (int32 MaterialIndex = 0; MaterialIndex < NumMaterials; ++MaterialIndex)
			{
				FString MaterialPath;
				MeshNode->GetStringAttribute(
					FString::Printf(TEXT("%s%d"), PrefabExport::AttrMaterialPrefix, MaterialIndex), MaterialPath);
				UMaterialInterface* Material =
					MaterialPath.IsEmpty() ? nullptr : LoadObject<UMaterialInterface>(nullptr, *MaterialPath);
				Materials.Add(Material);
			}

			return Materials;
		}

		// Collect the container's scene nodes in a stable (UID-sorted) order so the FBX is deterministic
		// across runs. UIDs are minted with a zero-padded index, so this sort is creation order.
		TArray<TPair<FString, const UInterchangeSceneNode*>> CollectSortedSceneNodes(
			const UInterchangeBaseNodeContainer* Container)
		{
			TArray<TPair<FString, const UInterchangeSceneNode*>> SceneNodes;
			Container->IterateNodesOfType<UInterchangeSceneNode>(
				[&SceneNodes](const FString& Uid, UInterchangeSceneNode* SceneNode)
				{
					SceneNodes.Emplace(Uid, SceneNode);
				});
			SceneNodes.Sort([](const TPair<FString, const UInterchangeSceneNode*>& A,
			                   const TPair<FString, const UInterchangeSceneNode*>& B)
				{
					return A.Key < B.Key;
				});
			return SceneNodes;
		}

		// Spawn one mesh proxy actor per scene node and reproduce the scene-node hierarchy on the actors.
		// Returns the spawned actors in scene-node order, so the caller can restrict the export to just
		// these and skip the transient world's default actors.
		TArray<AActor*> SpawnProxyActorsForContainer(UWorld* World, const UInterchangeBaseNodeContainer* Container)
		{
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			SpawnParameters.ObjectFlags = RF_Transient;

			const TArray<TPair<FString, const UInterchangeSceneNode*>> SceneNodes = CollectSortedSceneNodes(Container);

			// Spawned actor per scene-node UID (absent when a node could not be resolved/spawned). The
			// second pass reattaches these to reproduce the hierarchy; the level FBX exporter then emits
			// the matching parent/child nodes with relative transforms (bKeepHierarchy is on by default).
			TMap<FString, AActor*> ActorBySceneUid;
			ActorBySceneUid.Reserve(SceneNodes.Num());

			int32 Spawned = 0;
			int32 Failed = 0;
			for (const TPair<FString, const UInterchangeSceneNode*>& SceneNodePair : SceneNodes)
			{
				const FString& SceneUid = SceneNodePair.Key;
				const UInterchangeSceneNode* SceneNode = SceneNodePair.Value;

				FString MeshUid;
				if (!SceneNode->GetCustomAssetInstanceUid(MeshUid))
				{
					continue;
				}
				const UInterchangeMeshNode* MeshNode = Cast<UInterchangeMeshNode>(Container->GetNode(MeshUid));
				if (MeshNode == nullptr)
				{
					continue;
				}
				const TOptional<FInterchangeMeshPayLoadKey> PayloadKey = MeshNode->GetPayLoadKey();
				if (!PayloadKey.IsSet() || PayloadKey->UniqueId.IsEmpty())
				{
					continue;
				}

				FTransform Transform;
				SceneNode->GetCustomLocalTransform(Transform);
				const FString DisplayLabel = SceneNode->GetDisplayLabel();
				const FString& AssetPath = PayloadKey->UniqueId;

				AActor* SpawnedActor = nullptr;
				if (PayloadKey->Type == EInterchangeMeshPayLoadType::SKELETAL)
				{
					USkeletalMesh* Mesh = LoadObject<USkeletalMesh>(nullptr, *AssetPath);
					if (Mesh == nullptr)
					{
						UE_LOGF(LogInterchangePrefabExport, Warning, "  could not resolve skeletal mesh '%ls' -- skipping", *AssetPath);
						continue;
					}
					ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>(Transform.GetLocation(),
					                                                                  Transform.Rotator(),
					                                                                  SpawnParameters);
					if (Actor == nullptr)
					{
						++Failed;
						UE_LOGF(LogInterchangePrefabExport, Warning, "  SpawnActor<ASkeletalMeshActor> FAILED for mesh %ls", *AssetPath);
						continue;
					}
					Actor->SetActorScale3D(Transform.GetScale3D());
					USkeletalMeshComponent* MeshComponent = Actor->GetSkeletalMeshComponent();
					MeshComponent->SetMobility(EComponentMobility::Movable);
					MeshComponent->SetSkeletalMeshAsset(Mesh);
					const TArray<UMaterialInterface*> Materials = ResolveMaterialOverrides(MeshNode);
					for (int32 Index = 0; Index < Materials.Num(); ++Index)
					{
						if (Materials[Index] != nullptr)
						{
							MeshComponent->SetMaterial(Index, Materials[Index]);
						}
					}
#if WITH_EDITOR
					if (!DisplayLabel.IsEmpty())
					{
						Actor->SetActorLabel(DisplayLabel);
					}
#endif
					SpawnedActor = Actor;
					++Spawned;
					UE_LOGF(LogInterchangePrefabExport, Verbose, "  spawned SkeletalMeshActor '%ls' for mesh '%ls'",
						*Actor->GetName(), *AssetPath);
				}
				else
				{
					UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *AssetPath);
					if (Mesh == nullptr)
					{
						UE_LOGF(LogInterchangePrefabExport, Warning, "  could not resolve static mesh '%ls' -- skipping", *AssetPath);
						continue;
					}
					AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(Transform.GetLocation(),
					                                                              Transform.Rotator(),
					                                                              SpawnParameters);
					if (Actor == nullptr)
					{
						++Failed;
						UE_LOGF(LogInterchangePrefabExport, Warning, "  SpawnActor<AStaticMeshActor> FAILED for mesh %ls at %ls",
							*AssetPath, *Transform.GetLocation().ToString());
						continue;
					}
					Actor->SetActorScale3D(Transform.GetScale3D());
					UStaticMeshComponent* MeshComponent = Actor->GetStaticMeshComponent();
					// Movable so the hierarchy attachment below is honored (StaticMeshActor defaults to Static).
					MeshComponent->SetMobility(EComponentMobility::Movable);
					MeshComponent->SetStaticMesh(Mesh);
					const TArray<UMaterialInterface*> Materials = ResolveMaterialOverrides(MeshNode);
					for (int32 Index = 0; Index < Materials.Num(); ++Index)
					{
						if (Materials[Index] != nullptr)
						{
							MeshComponent->SetMaterial(Index, Materials[Index]);
						}
					}
#if WITH_EDITOR
					if (!DisplayLabel.IsEmpty())
					{
						Actor->SetActorLabel(DisplayLabel);
					}
#endif
					SpawnedActor = Actor;
					++Spawned;
					UE_LOGF(LogInterchangePrefabExport, Verbose, "  spawned StaticMeshActor '%ls' for mesh '%ls' at %ls",
						*Actor->GetName(), *AssetPath, *Transform.GetLocation().ToString());
				}

				ActorBySceneUid.Add(SceneUid, SpawnedActor);
			}

			// Reproduce the hierarchy. KeepWorldTransform leaves each actor where it was spawned, so the
			// exporter still sees correct world placement and derives the relative child transform.
			int32 Attached = 0;
			for (const TPair<FString, const UInterchangeSceneNode*>& SceneNodePair : SceneNodes)
			{
				const FString ParentUid = SceneNodePair.Value->GetParentUid();
				if (ParentUid.IsEmpty())
				{
					continue;
				}
				AActor* const* ChildActor = ActorBySceneUid.Find(SceneNodePair.Key);
				AActor* const* ParentActor = ActorBySceneUid.Find(ParentUid);
				if (ChildActor != nullptr && ParentActor != nullptr && *ChildActor != nullptr && *ParentActor != nullptr)
				{
					(*ChildActor)->AttachToActor(*ParentActor, FAttachmentTransformRules::KeepWorldTransform);
					++Attached;
				}
			}

			UE_LOGF(LogInterchangePrefabExport, Verbose, "SpawnProxyActorsForContainer: spawned=%d failed=%d attached=%d (scene nodes=%d)",
				Spawned, Failed, Attached, SceneNodes.Num());

			// Return the spawned actors in scene-node (UID) order.
			TArray<AActor*> Result;
			Result.Reserve(Spawned);
			for (const TPair<FString, const UInterchangeSceneNode*>& SceneNodePair : SceneNodes)
			{
				if (AActor* const* Actor = ActorBySceneUid.Find(SceneNodePair.Key))
				{
					if (*Actor != nullptr)
					{
						Result.Add(*Actor);
					}
				}
			}
			return Result;
		}

		// Serialize an Interchange node container to an FBX file at FilePath. Builds a transient UWorld
		// populated with mesh proxy actors (one per scene node) and dispatches to ULevelExporterFBX via
		// the standard UExporter::RunAssetExportTask path so all FBX export options remain consistent with
		// the rest of the editor.
		bool ExportContainerToFbxFile(const UInterchangeBaseNodeContainer* Container, const FString& FilePath, bool bAutomated)
		{
			if (Container == nullptr || FilePath.IsEmpty())
			{
				return false;
			}

			// Unique-per-call package and world names so repeated exports in one editor session
			// don't collide on UPackage/UWorld name lookup.
			const FString UniqueSuffix = FGuid::NewGuid().ToString(EGuidFormats::Short);
			const FString PackagePath = FString::Printf(TEXT("/Temp/EntityPrefabFbxExport_%s"), *UniqueSuffix);
			const FName WorldName(*FString::Printf(TEXT("EntityPrefabFbxExport_%s"), *UniqueSuffix));

			TStrongObjectPtr<UPackage> TransientPackage(CreatePackage(*PackagePath));
			TransientPackage->SetFlags(RF_Transient);

			UWorld* World = UWorld::CreateWorld(EWorldType::Inactive, /*bInformEngineOfWorld=*/false,
			                                    WorldName, TransientPackage.Get());
			if (World == nullptr)
			{
				return false;
			}

			ON_SCOPE_EXIT
			{
				World->DestroyWorld(/*bInformEngineOfWorld=*/false);
			};

			const TArray<AActor*> SpawnedActors = SpawnProxyActorsForContainer(World, Container);
			if (SpawnedActors.IsEmpty())
			{
				UE_LOGF(LogInterchangePrefabExport, Warning, "ExportContainerToFbxFile: container produced no mesh actors -- aborting");
				return false;
			}

			UE_LOGF(LogInterchangePrefabExport, Display, "ExportContainerToFbxFile: %d actors -> %ls", SpawnedActors.Num(), *FilePath);

			// The level FBX exporter walks PersistentLevel->Actors. A freshly created world carries default
			// actors (AWorldSettings, the default brush) that would otherwise appear as empty "WorldSettings"
			// and "Actor" nodes in the FBX. Restrict the array to just our spawned actors for the duration of
			// the export, then restore it so world teardown is unaffected. The World's cached WorldSettings
			// pointer is untouched, so anything the exporter reads via GetWorldSettings() still resolves.
			ULevel* PersistentLevel = World->PersistentLevel;
			TArray<TObjectPtr<AActor>> SavedActors;
			if (PersistentLevel != nullptr)
			{
				SavedActors = PersistentLevel->Actors;

				TArray<TObjectPtr<AActor>> ExportActors;
				ExportActors.Reserve(SpawnedActors.Num());
				for (AActor* SpawnedActor : SpawnedActors)
				{
					ExportActors.Add(SpawnedActor);
				}
				PersistentLevel->Actors = MoveTemp(ExportActors);

				UE_LOGF(LogInterchangePrefabExport, Verbose, "  exporting %d spawned actors (default world actors excluded)",
					PersistentLevel->Actors.Num());
			}

			TStrongObjectPtr<UAssetExportTask> ExportTask(NewObject<UAssetExportTask>());
			ExportTask->Object = World;
			ExportTask->Filename = FilePath;
			ExportTask->bSelected = false;
			ExportTask->bReplaceIdentical = true;
			ExportTask->bPrompt = false;
			ExportTask->bUseFileArchive = false;
			ExportTask->bWriteEmptyFiles = false;
			ExportTask->bAutomated = bAutomated;

			const bool bResult = UExporter::RunAssetExportTask(ExportTask.Get());
			UE_LOGF(LogInterchangePrefabExport, Verbose, "  RunAssetExportTask returned %d", bResult ? 1 : 0);

			// Restore the full actor list so DestroyWorld tears everything down cleanly.
			if (PersistentLevel != nullptr)
			{
				PersistentLevel->Actors = MoveTemp(SavedActors);
			}

			return bResult;
		}
	} // namespace Private

} // namespace UE::Interchange::Exporter

bool UEntityPrefabFbxWriter::Export(UInterchangeBaseNodeContainer* BaseNodeContainer) const
{
	using namespace UE::Interchange::Exporter;

	if (BaseNodeContainer == nullptr)
	{
		return false;
	}

	// Destination + automated flag live on the root export-info node.
	FString DestinationFile;
	FString AutomatedString;
	if (const UInterchangeBaseNode* RootNode = BaseNodeContainer->GetNode(PrefabExport::RootNodeUid))
	{
		RootNode->GetStringAttribute(PrefabExport::AttrDestinationFile, DestinationFile);
		RootNode->GetStringAttribute(PrefabExport::AttrAutomated, AutomatedString);
	}
	if (DestinationFile.IsEmpty())
	{
		UE_LOGF(LogInterchangePrefabExport, Warning, "Export: no destination file on container root -- aborting");
		return false;
	}
	const bool bAutomated = AutomatedString == TEXT("1");

	// The container is the complete description of the export; we read its scene/mesh nodes directly
	// (resolving assets, transforms, materials, and hierarchy) to drive ULevelExporterFBX.
	return Private::ExportContainerToFbxFile(BaseNodeContainer, DestinationFile, bAutomated);
}

namespace UE::Interchange::Exporter
{
	bool ExportToFbx(UInterchangeBaseNodeContainer* Container, const FString& FilePath, bool bAutomated)
	{
		if (Container == nullptr || FilePath.IsEmpty())
		{
			return false;
		}

		StampExportInfo(*Container, FilePath, bAutomated);
		TStrongObjectPtr<UEntityPrefabFbxWriter> Writer(NewObject<UEntityPrefabFbxWriter>());
		return Writer->Export(Container);
	}

} // namespace UE::Interchange::Exporter
