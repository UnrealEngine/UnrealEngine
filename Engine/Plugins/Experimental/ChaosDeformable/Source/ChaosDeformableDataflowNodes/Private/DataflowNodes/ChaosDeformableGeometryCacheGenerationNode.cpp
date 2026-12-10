// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowNodes/ChaosDeformableGeometryCacheGenerationNode.h"

#include "Chaos/CacheCollection.h"
#include "Chaos/CacheManagerActor.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "ChaosFlesh/FleshCollectionEngineUtility.h" // for ChaosFlesh::GetMeshId
#include "ChaosFlesh/RenderMeshReader.h"
#include "ChaosFlesh/TetAndSurfaceBindings.h"
#include "ChaosFlesh/TetrahedralCollection.h"
#include "ChaosUnifiedDeformableSolver/DeformableEmbeddedBindingsFacade.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosFlesh/FleshAsset.h"
#include "ContentBrowserModule.h"
#include "Dataflow/DataflowContent.h"
#include "Dataflow/DataflowEditorToolkit.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowSimulationGeometryCache.h"
#include "Dataflow/DataflowSimulationScene.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GameFramework/Actor.h"
#include "GeometryCache.h"
#include "GeometryCollection/Facades/CollectionTetrahedralBindingsFacade.h"
#include "GeometryCollection/GeometryCollection.h"
#include "IContentBrowserSingleton.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Notifications/SNotificationList.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ChaosDeformableGeometryCacheGenerationNode)

#define LOCTEXT_NAMESPACE "ChaosDeformableGeometryCacheGenerationNode"

DEFINE_LOG_CATEGORY_STATIC(LogDeformableGeometryCacheNode, Log, All);

namespace UE::Chaos::Deformable::Private
{
	// The simulation mesh of a single target soft body (piece), extracted from its deformable collection.
	struct FPieceSimMesh
	{
		TArray<FVector3f> SimVertices;
		TArray<FIntVector> SurfaceTriangles;
		TArray<FIntVector4> Tetrahedra; // empty for cloth (surface-only)
		FGuid AssetGuid;
		bool bValid = false;
	};

	static FPieceSimMesh ExtractPieceSimMesh(const FChaosDeformablePiece& Piece)
	{
		FPieceSimMesh Out;
		if (Piece.Collections.Num() == 0)
		{
			return Out;
		}
		const TSharedRef<const FManagedArrayCollection>& Collection = Piece.Collections[0];
		Out.AssetGuid = Piece.AssetGuid;

		if (Piece.Type == EChaosDeformablePieceAssetType::Cloth)
		{
			const UE::Chaos::ClothAsset::FCollectionClothConstFacade ClothFacade(Collection);
			if (!ClothFacade.IsValid())
			{
				return Out;
			}
			const TConstArrayView<FVector3f> SimPositions = ClothFacade.GetSimPosition3D();
			const TConstArrayView<FIntVector3> SimIndices = ClothFacade.GetSimIndices3D();
			Out.SimVertices = TArray<FVector3f>(SimPositions);
			Out.SurfaceTriangles.Reserve(SimIndices.Num());
			for (const FIntVector3& Tri : SimIndices)
			{
				Out.SurfaceTriangles.Add(FIntVector(Tri[0], Tri[1], Tri[2]));
			}
			Out.bValid = Out.SimVertices.Num() > 0 && Out.SurfaceTriangles.Num() > 0;
		}
		else // Flesh
		{
			const TManagedArray<FVector3f>* Vertex = Collection->FindAttribute<FVector3f>("Vertex", FGeometryCollection::VerticesGroup);
			const TManagedArray<FIntVector4>* Tetrahedron = Collection->FindAttribute<FIntVector4>(FTetrahedralCollection::TetrahedronAttribute, FTetrahedralCollection::TetrahedralGroup);
			const TManagedArray<FIntVector>* Triangle = Collection->FindAttribute<FIntVector>("Indices", FGeometryCollection::FacesGroup);
			if (!Vertex || !Tetrahedron)
			{
				return Out;
			}
			Out.SimVertices = TArray<FVector3f>(Vertex->GetConstArray());
			Out.Tetrahedra = TArray<FIntVector4>(Tetrahedron->GetConstArray());
			if (Triangle)
			{
				Out.SurfaceTriangles = TArray<FIntVector>(Triangle->GetConstArray());
			}
			Out.bValid = Out.SimVertices.Num() > 0 && Out.Tetrahedra.Num() > 0;
		}
		return Out;
	}

	// Resolve the soft-body GUID a target asset refers to (invalid if none/array), used to pick which piece to bind to.
	static FGuid GetTargetAssetGuid(const FDeformableSupportedAssetOrArrayType& InTargetAsset)
	{
		if (InTargetAsset.IsArray())
		{
			return FGuid();
		}
		if (const TObjectPtr<UChaosClothAssetBase> ClothAsset = InTargetAsset.Get<UChaosClothAssetBase>())
		{
			return ClothAsset->GetAssetGuid(0);
		}
		if (const TObjectPtr<UFleshAsset> FleshAsset = InTargetAsset.Get<UFleshAsset>())
		{
			return FleshAsset->GetAssetGuid();
		}
		return FGuid();
	}

	static void ShowToast(const FText& Message, const bool bSuccess, const float Duration = 6.f)
	{
		FNotificationInfo Info(Message);
		Info.ExpireDuration = Duration;
		Info.bUseSuccessFailIcons = true;
		if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
		{
			Item->SetCompletionState(bSuccess ? SNotificationItem::CS_Success : SNotificationItem::CS_Fail);
		}
	}

	// Find the UDataflow that owns the given graph (null if none). The node belongs to a graph, not directly to an asset.
	static UDataflow* FindOwningDataflow(const TSharedPtr<UE::Dataflow::FGraph>& Graph)
	{
		if (!Graph)
		{
			return nullptr;
		}
		for (TObjectIterator<UDataflow> It; It; ++It)
		{
			if (It->GetDataflowGraph().Get() == Graph.Get())
			{
				return *It;
			}
		}
		return nullptr;
	}

	// Find the open Dataflow editor toolkit that owns the given dataflow graph (null if not open).
	static FDataflowEditorToolkit* FindOwningToolkit(const TSharedPtr<UE::Dataflow::FGraph>& Graph)
	{
		UDataflow* const OwningDataflow = FindOwningDataflow(Graph);
		if (!OwningDataflow || !GEditor)
		{
			return nullptr;
		}
		UAssetEditorSubsystem* const AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		if (!AssetEditorSubsystem)
		{
			return nullptr;
		}
		// The deformable editor opens on the UDeformableAsset (the owner), with the UDataflow as a sub-object; search both.
		TArray<IAssetEditorInstance*> EditorInstances = AssetEditorSubsystem->FindEditorsForAssetAndSubObjects(OwningDataflow);
		for (IAssetEditorInstance* EditorInstance : EditorInstances)
		{
			if (EditorInstance && EditorInstance->GetEditorName() == "DataflowEditor")
			{
				// The Dataflow editor's IAssetEditorInstance is its FDataflowEditorToolkit (see AssetDefinition_DataflowAsset.cpp).
				return static_cast<FDataflowEditorToolkit*>(EditorInstance);
			}
		}
		return nullptr;
	}

	// Create (or load if it already exists) a geometry cache asset at the given long package name.
	static UGeometryCache* CreateOrLoadGeometryCache(const FString& PackageName)
	{
		const FName AssetName(FPackageName::GetLongPackageAssetName(PackageName));
		if (UPackage* const Package = CreatePackage(*PackageName))
		{
			LoadPackage(nullptr, *PackageName, LOAD_Quiet | LOAD_EditorOnly);
			UGeometryCache* Asset = FindObject<UGeometryCache>(Package, *AssetName.ToString());
			if (!Asset)
			{
				Asset = NewObject<UGeometryCache>(Package, *AssetName.ToString(), RF_Public | RF_Standalone | RF_Transactional);
				Asset->MarkPackageDirty();
				FAssetRegistryModule::AssetCreated(Asset);
			}
			return Asset;
		}
		return nullptr;
	}

	// Open a save-asset dialog and create a blank geometry cache asset (null if cancelled). Mirrors the preview scene's New Geometry Cache.
	static UGeometryCache* NewGeometryCacheDialog(const UObject* NamingAsset)
	{
		FSaveAssetDialogConfig Config;
		if (NamingAsset)
		{
			// Default the dialog to the naming asset's home directory so the new cache is created next to it.
			const FString PackageName = NamingAsset->GetOutermost()->GetName();
			if (FPackageName::IsValidLongPackageName(PackageName))
			{
				Config.DefaultPath = FPackageName::GetLongPackagePath(PackageName);
			}
			Config.DefaultAssetName = FString::Printf(TEXT("GeometryCache_%s"), *NamingAsset->GetName());
		}
		Config.AssetClassNames.Add(UGeometryCache::StaticClass()->GetClassPathName());
		Config.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::Disallow;
		Config.DialogTitleOverride = LOCTEXT("NewGeometryCacheDialogTitle", "New Geometry Cache As");

		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
		FString NewPackageName;
		FText OutError;
		for (bool bFilenameValid = false; !bFilenameValid; bFilenameValid = FFileHelper::IsFilenameValidForSaving(NewPackageName, OutError))
		{
			const FString AssetPath = ContentBrowserModule.Get().CreateModalSaveAssetDialog(Config);
			if (AssetPath.IsEmpty())
			{
				return nullptr;
			}
			NewPackageName = FPackageName::ObjectPathToPackageName(AssetPath);
		}
		return CreateOrLoadGeometryCache(NewPackageName);
	}

	// Locate the UDeformableComponent (the IDataflowGeometryCachable) on the preview actor, preferring the one whose asset matches ExpectedAsset when the actor carries more than one.
	static UDeformableComponent* FindPreviewDeformableComponent(AActor* PreviewActor, const UDeformableAsset* ExpectedAsset)
	{
		if (!PreviewActor)
		{
			return nullptr;
		}
		TInlineComponentArray<UDeformableComponent*> Components;
		PreviewActor->GetComponents(Components);
		if (ExpectedAsset)
		{
			for (UDeformableComponent* const Component : Components)
			{
				if (Component && Component->GetAsset() == ExpectedAsset)
				{
					return Component;
				}
			}
		}
		return Components.Num() > 0 ? Components[0] : nullptr;
	}
}

FChaosDeformableGeometryCacheGenerationNode::FChaosDeformableGeometryCacheGenerationNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
	, CreateBindings(FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
		{
			using namespace UE::Chaos::Deformable;

			UDeformableAsset* const Asset = ResolveDeformableAsset();
			const TObjectPtr<const USkeletalMesh> SkeletalMesh = GetValue(Context, &SkeletalMeshIn);
			const TObjectPtr<const UStaticMesh> StaticMesh = GetValue(Context, &StaticMeshIn);
			if (!Asset)
			{
				Private::ShowToast(bUseCurrentAsset
					? LOCTEXT("CreateBindings_NoCurrentAsset", "No deformable asset in the preview scene. Open the deformable's Dataflow editor first.")
					: LOCTEXT("CreateBindings_NoAsset", "Assign a Deformable Asset (or enable Use Current Asset) before creating bindings."), /*bSuccess*/ false);
				return;
			}
			if (!SkeletalMesh && !StaticMesh)
			{
				Private::ShowToast(LOCTEXT("CreateBindings_NoMesh", "Connect a skeletal or static render mesh before creating bindings."), /*bSuccess*/ false);
				return;
			}

			// Read the render mesh to embed.
			FString MeshId;
			TArray<ChaosFlesh::FRenderMeshLODData> RenderLODs;
			if (SkeletalMesh)
			{
				MeshId = ChaosFlesh::GetMeshId(SkeletalMesh, /*bUseImportModel*/ false);
				ChaosFlesh::ReadRenderMeshLODs(SkeletalMesh, /*bUseImportModel*/ false, RenderLODs);
			}
			else
			{
				MeshId = ChaosFlesh::GetMeshId(StaticMesh);
				ChaosFlesh::ReadRenderMeshLODs(StaticMesh, RenderLODs);
			}
			if (RenderLODs.Num() == 0)
			{
				Private::ShowToast(FText::Format(LOCTEXT("CreateBindings_NoRenderGeo", "No render geometry read from mesh '{0}'."), FText::FromString(MeshId)), /*bSuccess*/ false);
				return;
			}

			// If a target soft body was provided, bind only to that piece; otherwise bind against each piece and keep the
			// best-matching embedding (most hits, fewest orphans) -- the common one-mesh-to-one-body case auto-targets the right piece.
			const FGuid TargetGuid = Private::GetTargetAssetGuid(GetValue(Context, &TargetAsset));

			FManagedArrayCollection BestBindings;
			FGuid BestGuid;
			int32 BestScore = TNumericLimits<int32>::Lowest();
			int32 BestPieceIndex = INDEX_NONE;

			const TArray<FChaosDeformablePiece>& Pieces = Asset->GetPieces();
			for (int32 PieceIdx = 0; PieceIdx < Pieces.Num(); ++PieceIdx)
			{
				if (TargetGuid.IsValid() && Pieces[PieceIdx].AssetGuid != TargetGuid)
				{
					continue;
				}
				const Private::FPieceSimMesh Target = Private::ExtractPieceSimMesh(Pieces[PieceIdx]);
				if (!Target.bValid)
				{
					continue;
				}

				FManagedArrayCollection PieceBindings;
				GeometryCollection::Facades::FTetrahedralBindings TetBindings(PieceBindings);
				TetBindings.DefineSchema();
				FDeformableEmbeddedBindingsFacade EmbedFacade(PieceBindings);
				const FName BindingMeshId = FDeformableEmbeddedBindingsFacade::MakeBindingMeshId(Target.AssetGuid, MeshId);

				int32 PieceScore = 0;
				for (int32 LOD = 0; LOD < RenderLODs.Num(); ++LOD)
				{
					ChaosFlesh::FTetSurfaceBindingsParams Params;
					Params.SimVertices = Target.SimVertices;
					Params.Tetrahedra = Target.Tetrahedra;
					Params.SurfaceTriangles = Target.SurfaceTriangles;
					Params.RenderVertices = RenderLODs[LOD].Vertices;
					Params.RenderNeighborNodes = &RenderLODs[LOD].NeighborNodes;
					Params.bDoSurfaceProjection = bDoSurfaceProjection;
					Params.bDoOrphanReparenting = bDoOrphanReparenting;
					Params.SurfaceProjectionSearchRadius = SurfaceProjectionSearchRadius;

					ChaosFlesh::FTetSurfaceBindingsResult Result;
					ChaosFlesh::GenerateTetAndSurfaceBindings(Params, Result);

					TetBindings.AddBindingsGroup(/*TetMeshIdx = */ 0, BindingMeshId, LOD);
					TetBindings.SetBindingsData(Result.Parents, Result.Weights, Result.Offsets, Result.Masks);
					EmbedFacade.AddEmbedding(Target.AssetGuid, MeshId, LOD);

					PieceScore += Result.NumTetHits + Result.NumTriHits - Result.NumOrphans;

					UE_LOGF(LogDeformableGeometryCacheNode, Display,
						"GeometryCacheGeneration CreateBindings - mesh '%ls' LOD %d into soft body %ls (piece %d): in-tet %d, on-surface %d, reparented %d, orphaned %d",
						*MeshId, LOD, *Target.AssetGuid.ToString(), PieceIdx, Result.NumTetHits, Result.NumTriHits, Result.NumAdoptions, Result.NumOrphans);
				}

				if (PieceScore > BestScore)
				{
					BestScore = PieceScore;
					BestBindings = MoveTemp(PieceBindings);
					BestGuid = Target.AssetGuid;
					BestPieceIndex = PieceIdx;
				}
			}

			if (BestPieceIndex == INDEX_NONE)
			{
				if (TargetGuid.IsValid())
				{
					Private::ShowToast(LOCTEXT("CreateBindings_NoTargetPiece", "The target soft body is not part of this deformable asset, or has no bindable sim mesh."), /*bSuccess*/ false);
				}
				else
				{
					Private::ShowToast(LOCTEXT("CreateBindings_NoValidPiece", "The deformable asset has no soft body to embed the render mesh into."), /*bSuccess*/ false);
				}
				return;
			}

			NodeBindings = MoveTemp(BestBindings);
			BoundMeshId = MeshId;
			BoundAssetGuid = BestGuid;
			UpdateBindingsStatus(Context);

			Private::ShowToast(FText::Format(LOCTEXT("CreateBindings_Success", "Created bindings for '{0}' (soft body {1})."), FText::FromString(MeshId), FText::FromString(BestGuid.ToString())), /*bSuccess*/ true);
		}))
	, RefreshFromPreview(FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
		{
			RefreshFromPreviewImpl(Context);
		}))
	, NewGeometryCache(FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
		{
			NewGeometryCacheImpl(Context);
		}))
	, GenerateGeometryCache(FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
		{
			GenerateGeometryCacheImpl(Context);
		}))
{
	RegisterInputConnection(&TargetAsset);
	RegisterInputConnection(&StaticMeshIn);
	RegisterInputConnection(&SkeletalMeshIn);
	RegisterInputConnection(&GeometryCacheAsset);
	RegisterOutputConnection(&NodeBindings).SetCanHidePin(true).SetPinIsHidden(true);
}

void FChaosDeformableGeometryCacheGenerationNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	// The single (hidden) output forwards the node bindings so the Geometry Spreadsheet can inspect them, while baking stays button-driven.
	if (Out->IsA(&NodeBindings))
	{
		SetValue(Context, NodeBindings, &NodeBindings);
	}
}

void FChaosDeformableGeometryCacheGenerationNode::GenerateGeometryCacheImpl(UE::Dataflow::FContext& Context)
{
	using namespace UE::Chaos::Deformable;

	if (!bHasBindings)
	{
		Private::ShowToast(LOCTEXT("Generate_NoBindings", "No bindings on this node. Click Create Bindings first."), /*bSuccess*/ false);
		return;
	}

	// Sync the displayed cache/frame-rate/time-range to the live preview before baking, so the fields match what will be used.
	if (bInheritPreviewSceneSettings)
	{
		RefreshFromPreviewImpl(Context);
	}

	// The bake needs the live preview component (in the open Dataflow editor) to replay the recorded cache and produce per-frame sim positions.
	FDataflowEditorToolkit* const Toolkit = Private::FindOwningToolkit(GetDataflowGraph());
	if (!Toolkit)
	{
		Private::ShowToast(LOCTEXT("Generate_NoEditor", "Open the deformable's Dataflow editor before generating."), /*bSuccess*/ false);
		return;
	}
	const TSharedPtr<FDataflowSimulationScene> SimulationScene = Toolkit->GetSimulationScene();
	if (!SimulationScene)
	{
		Private::ShowToast(LOCTEXT("Generate_NoScene", "The Dataflow editor has no simulation scene."), /*bSuccess*/ false);
		return;
	}

	// Resolve cache + frame rate: inherit pulls them from the preview scene at bake time; otherwise the node's own fields are used.
	// The geometry cache target and embedded mesh come from the node (via input pins or local fields).
	UChaosCacheCollection* ResolvedCache = CacheCollection;
	UGeometryCache* ResolvedGeometryCache = GetValue(Context, &GeometryCacheAsset);
	const USkeletalMesh* ResolvedSkeletalMesh = GetValue(Context, &SkeletalMeshIn);
	const UStaticMesh* ResolvedStaticMesh = GetValue(Context, &StaticMeshIn);
	float ResolvedFrameRate = float(FrameRate);

	if (bInheritPreviewSceneSettings)
	{
		// Read the LIVE scene description (CacheParams.TimeRange is synced from animation length), not the persisted defaults.
		if (const UDataflowSimulationSceneDescription* const SceneDescription = SimulationScene->GetPreviewSceneDescription())
		{
			ResolvedCache = SceneDescription->CacheAsset;
			ResolvedFrameRate = float(SceneDescription->CacheParams.FrameRate);
		}
	}

	if (!ResolvedCache)
	{
		Private::ShowToast(LOCTEXT("Generate_NoCache", "No recorded simulation cache. Record a simulation in the preview scene first."), /*bSuccess*/ false);
		return;
	}
	if (!ResolvedGeometryCache)
	{
		Private::ShowToast(LOCTEXT("Generate_NoGeometryCache", "No Geometry Cache asset assigned. Use New Geometry Cache to create one."), /*bSuccess*/ false);
		return;
	}
	const bool bUseSkeletalMesh = ResolvedSkeletalMesh != nullptr;
	const bool bUseStaticMesh = ResolvedStaticMesh != nullptr;
	if (!bUseSkeletalMesh && !bUseStaticMesh)
	{
		Private::ShowToast(LOCTEXT("Generate_NoEmbeddedMesh", "Connect a skeletal or static render mesh to bake."), /*bSuccess*/ false);
		return;
	}

	// Rebuild the preview scene so the replayed cache and the component's particle ranges are in sync (matches the preview panel path).
	SimulationScene->ResetSimulationScene();
	SimulationScene->CreateSimulationScene();

	AActor* const RootActor = SimulationScene->GetRootActor();
	AActor* const PreviewActor = SimulationScene->GetPreviewActor();
	AChaosCacheManager* const CacheManager = Cast<AChaosCacheManager>(RootActor);
	UDeformableComponent* const DeformableComponent = Private::FindPreviewDeformableComponent(PreviewActor, ResolveDeformableAsset());
	if (!CacheManager || !DeformableComponent)
	{
		Private::ShowToast(LOCTEXT("Generate_NoPreview", "The preview scene is missing its cache manager or deformable component."), /*bSuccess*/ false);
		return;
	}

	// The node bindings are keyed by an asset's piece GUIDs, but the bake replays the cache through the preview component's
	// asset. When not using the current asset, the assigned asset must match it or the bindings will not resolve.
	UDeformableAsset* const PreviewAsset = Cast<UDeformableAsset>(DeformableComponent->GetAsset());
	if (!bUseCurrentAsset && DeformableAsset != PreviewAsset)
	{
		Private::ShowToast(LOCTEXT("Generate_AssetMismatch", "The assigned Deformable Asset does not match the one in the preview scene. Enable Use Current Asset, or assign the asset the preview is simulating."), /*bSuccess*/ false);
		return;
	}

	const FString MeshId = bUseSkeletalMesh
		? ChaosFlesh::GetMeshId(ResolvedSkeletalMesh, /*bUseImportModel*/ false)
		: ChaosFlesh::GetMeshId(ResolvedStaticMesh);
	const FString MeshName = bUseSkeletalMesh ? ResolvedSkeletalMesh->GetName() : ResolvedStaticMesh->GetName();

	const int32 NumFrames = SimulationScene->GetNumFrames();
	const float DeltaTime = SimulationScene->GetDeltaTime();

	TArray<TArray<FVector3f>> RenderPositions;
	RenderPositions.SetNum(NumFrames);
	int32 MaxPositions = 0;
	float Time = 0.f;
	for (int32 Frame = 0; Frame < NumFrames; ++Frame)
	{
		CacheManager->SetStartTime(Time); // cache time range is [0, (NumFrames-1)*dt]
		RenderPositions[Frame] = UDeformableComponent::ComputeGeometryCachePositions(*DeformableComponent, MeshId, NodeBindings);
		MaxPositions = FMath::Max(MaxPositions, RenderPositions[Frame].Num());
		Time += DeltaTime;
	}

	// No deformed positions means the embedded mesh has no node bindings matching the live component (e.g. a different mesh).
	if (MaxPositions == 0)
	{
		UE_LOGF(LogDeformableGeometryCacheNode, Error, "GeometryCacheGeneration - No deformed positions produced for '%ls'.", *MeshName);
		Private::ShowToast(FText::Format(LOCTEXT("Generate_NoPositions", "No deformed positions for '{0}'. Re-create bindings against this mesh."), FText::FromString(MeshName)), /*bSuccess*/ false);
		return;
	}

	if (bUseSkeletalMesh)
	{
		const TOptional<TArray<int32>> OptionalMap = DeformableComponent->GetMeshImportVertexMap(*ResolvedSkeletalMesh);
		if (!OptionalMap)
		{
			UE_LOGF(LogDeformableGeometryCacheNode, Error, "GeometryCacheGeneration - Failed to get MeshImportVertexMap for '%ls'.", *MeshName);
			Private::ShowToast(FText::Format(LOCTEXT("Generate_NoVertexMap", "Could not get the import vertex map for '{0}'. It should be an imported skeletal mesh."), FText::FromString(MeshName)), /*bSuccess*/ false);
			return;
		}
		const TArray<int32>& Map = OptionalMap.GetValue();
		const TArray<uint32> ImportedVertexNumbers = TArray<uint32>(reinterpret_cast<const uint32*>(Map.GetData()), Map.Num());
		UE::DataflowSimulationGeometryCache::SaveGeometryCache(*ResolvedGeometryCache, ResolvedFrameRate, *ResolvedSkeletalMesh, ImportedVertexNumbers, RenderPositions);
	}
	else // bUseStaticMesh
	{
		UE::DataflowSimulationGeometryCache::SaveGeometryCache(*ResolvedGeometryCache, ResolvedFrameRate, *ResolvedStaticMesh, RenderPositions);
	}

	UE::DataflowSimulationGeometryCache::SavePackage(*ResolvedGeometryCache);

	// Re-sync the displayed settings to the preview after a successful bake.
	if (bInheritPreviewSceneSettings)
	{
		RefreshFromPreviewImpl(Context);
	}

	Private::ShowToast(FText::Format(LOCTEXT("Generate_Success", "Generated geometry cache '{0}' ({1} frames) from '{2}'."),
		FText::FromString(ResolvedGeometryCache->GetName()), FText::AsNumber(NumFrames), FText::FromString(MeshName)), /*bSuccess*/ true);
}

void FChaosDeformableGeometryCacheGenerationNode::NewGeometryCacheImpl(UE::Dataflow::FContext& Context)
{
	// Open the save dialog in the deformable asset's directory (falling back to the cache collection) so the new cache lands next to it.
	const UObject* NamingAsset = ResolveDeformableAsset();
	if (!NamingAsset)
	{
		NamingAsset = CacheCollection;
	}
	if (UGeometryCache* const NewCache = UE::Chaos::Deformable::Private::NewGeometryCacheDialog(NamingAsset))
	{
		GeometryCacheAsset = NewCache;
	}
}

void FChaosDeformableGeometryCacheGenerationNode::RefreshFromPreviewImpl(UE::Dataflow::FContext& Context)
{
	// Read the LIVE scene description (its CacheParams.TimeRange is synced from the animation length), not the
	// persisted UDataflow::Preview* defaults which can be stale.
	const FDataflowEditorToolkit* const Toolkit = UE::Chaos::Deformable::Private::FindOwningToolkit(GetDataflowGraph());
	const TSharedPtr<FDataflowSimulationScene> SimulationScene = Toolkit ? Toolkit->GetSimulationScene() : nullptr;
	const UDataflowSimulationSceneDescription* const SceneDescription = SimulationScene ? SimulationScene->GetPreviewSceneDescription() : nullptr;
	if (!SceneDescription)
	{
		UE::Chaos::Deformable::Private::ShowToast(LOCTEXT("Refresh_NoScene", "Could not reach the preview scene to refresh from. Open the deformable's Dataflow editor first."), /*bSuccess*/ false);
		return;
	}
	CacheCollection = SceneDescription->CacheAsset;
	FrameRate = SceneDescription->CacheParams.FrameRate;
	TimeRange = SceneDescription->CacheParams.TimeRange;
}

UDeformableAsset* FChaosDeformableGeometryCacheGenerationNode::ResolveDeformableAsset() const
{
	if (!bUseCurrentAsset)
	{
		return DeformableAsset;
	}
	// Use the asset the preview scene is simulating (the editor's owner) -- the bake is physically tied to it.
	if (const FDataflowEditorToolkit* const Toolkit = UE::Chaos::Deformable::Private::FindOwningToolkit(GetDataflowGraph()))
	{
		if (const UDataflowBaseContent* const EditorContent = Toolkit->GetEditorContent())
		{
			return Cast<UDeformableAsset>(EditorContent->GetDataflowOwner());
		}
	}
	return nullptr;
}

void FChaosDeformableGeometryCacheGenerationNode::UpdateBindingsStatus(UE::Dataflow::FContext& Context)
{
	// Default to the not-valid (yellow) indicator; only the fully-valid path below turns it green.
	const FLinearColor YellowColor(1.f, 0.85f, 0.f);
	BindingsStatusColor = YellowColor;

	const UE::Chaos::Deformable::FDeformableEmbeddedBindingsFacade EmbedFacade(NodeBindings);
	if (!EmbedFacade.IsValid() || EmbedFacade.NumEmbeddings() == 0)
	{
		bHasBindings = false;
		BindingsStatus = TEXT("None");
		return;
	}
	bHasBindings = true;

	// Stale if the connected render mesh differs from the one the bindings were built for.
	const TObjectPtr<const USkeletalMesh> SkeletalMesh = GetValue(Context, &SkeletalMeshIn);
	const TObjectPtr<const UStaticMesh> StaticMesh = GetValue(Context, &StaticMeshIn);
	const FString CurrentMeshId = SkeletalMesh ? ChaosFlesh::GetMeshId(SkeletalMesh, /*bUseImportModel*/ false)
		: (StaticMesh ? ChaosFlesh::GetMeshId(StaticMesh) : FString());
	if (!CurrentMeshId.IsEmpty() && CurrentMeshId != BoundMeshId)
	{
		BindingsStatus = FString::Printf(TEXT("Stale: render mesh changed (bound to '%s')"), *BoundMeshId);
		return;
	}

	// Stale if the bound soft body is no longer part of the resolved deformable asset.
	if (const UDeformableAsset* const Asset = ResolveDeformableAsset())
	{
		const bool bGuidPresent = Asset->GetPieces().ContainsByPredicate(
			[this](const FChaosDeformablePiece& Piece) { return Piece.AssetGuid == BoundAssetGuid; });
		if (!bGuidPresent)
		{
			BindingsStatus = TEXT("Stale: bound soft body is not in the current deformable asset");
			return;
		}
	}

	BindingsStatus = FString::Printf(TEXT("Valid: %s"), *BoundMeshId);
	BindingsStatusColor = FLinearColor::Green;
}

void FChaosDeformableGeometryCacheGenerationNode::OnPropertyChanged(UE::Dataflow::FContext& Context, const FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::OnPropertyChanged(Context, InPropertyChangedEvent);
	UpdateBindingsStatus(Context);
}

#undef LOCTEXT_NAMESPACE
