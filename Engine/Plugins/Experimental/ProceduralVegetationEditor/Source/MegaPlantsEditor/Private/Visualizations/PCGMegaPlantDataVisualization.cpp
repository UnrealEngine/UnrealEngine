// Copyright Epic Games, Inc. All Rights Reserved.

#include "PCGMegaPlantDataVisualization.h"

#include "AdvancedPreviewScene.h"
#include "EditorViewportClient.h"
#include "GeometryCollectionToDynamicMesh.h"
#include "MegaPlantBoneComponent.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGDataVisualization.h"
#include "PCGEditorSettings.h"
#include "PlanarCut.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LineBatchComponent.h"
#include "Facades/MegaPlantFoliageFacade.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "GeometryCollection/Facades/CollectionRenderingFacade.h"
#include "Helpers/MegaPlantUtilities.h"
#include "PCGMegaPlantData.h"
#include "Components/TextRenderComponent.h"
#include "Visualizations/MegaPlantSkeletonVisualizerComponent.h"

#define LOCTEXT_NAMESPACE "PCGManagedArrayCollectionDataVisualization"

class UMegaPlantBoneComponent;

DEFINE_LOG_CATEGORY(LogMegaPlantDataVisualization);

FPCGMegaPlantDataVisualization::FPCGMegaPlantDataVisualization()
{
	UPCGEditorSettings* PCGEditorSettings = GetMutableDefault<UPCGEditorSettings>();
	PCGEditorSettings->bAutoFocusViewport = false;

	RegisterVisualizations();
}

void FPCGMegaPlantDataVisualization::RegisterVisualizations()
{
	RenderMap.Add(EMegaPlantRenderType::Skeleton, FMegaPlantRenderCallback::CreateRaw(this, &FPCGMegaPlantDataVisualization::SkeletonRenderer));
	RenderMap.Add(EMegaPlantRenderType::Mesh, FMegaPlantRenderCallback::CreateRaw(this, &FPCGMegaPlantDataVisualization::MeshRenderer));
	RenderMap.Add(EMegaPlantRenderType::Foliage, FMegaPlantRenderCallback::CreateRaw(this, &FPCGMegaPlantDataVisualization::FoliageRenderer));
	RenderMap.Add(EMegaPlantRenderType::Bones, FMegaPlantRenderCallback::CreateRaw(this, &FPCGMegaPlantDataVisualization::BonesRenderer));
}

void FPCGMegaPlantDataVisualization::ExecuteDebugDisplay(FPCGContext* Context, const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data,
                                                         AActor* TargetActor) const
{
	const UPCGMegaPlantData* ManagedArrayCollectionData = CastChecked<UPCGMegaPlantData>(Data);
	UPCGComponent* SourcePCGComponent = Cast<UPCGComponent>(Context->ExecutionSource.Get());
	if (!ManagedArrayCollectionData || !SourcePCGComponent)
	{
		return;
	}
}

FPCGSetupSceneFunc FPCGMegaPlantDataVisualization::GetViewportSetupFunc(const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data) const
{
	return [this, WeakData=TWeakObjectPtr<const UPCGMegaPlantData>(Cast<UPCGMegaPlantData>(Data))](
		FPCGSceneSetupParams& InOutParams)
	{
		check(InOutParams.Scene);

		if (!WeakData.IsValid())
		{
			UE_LOG(LogMegaPlantDataVisualization, Error, TEXT("Failed to setup data viewport, the data was lost or invalid."));
			return;
		}

		const FManagedArrayCollection& Collection = WeakData->GetCollection();

		FBoxSphereBounds Bounds(ForceInit);

		for (const EMegaPlantRenderType& RenderType : WeakData->GetRenderType())
		{
			if (RenderMap.Contains(RenderType))
			{
				InOutParams.Scene->GetLineBatcher()->Flush();
				RenderMap[RenderType].Execute(Collection, InOutParams, Bounds);
			}
		}

		if (!InOutParams.Scene->IsGridEnabled())
		{
			InOutParams.Scene->HandleToggleGrid();
		}
		if (!InOutParams.Scene->IsEnvironmentEnabled())
		{
			InOutParams.Scene->HandleToggleEnvironment();
		}
		if (!InOutParams.Scene->IsPostProcessingEnabled())
		{
			InOutParams.Scene->HandleTogglePostProcessing();
		}

		UStaticMesh* MannequinMesh = LoadObject<UStaticMesh>(
			nullptr,
			TEXT("/MegaPlants/Mannequin/Viewport_Mannequin_T_Pose.Viewport_Mannequin_T_Pose")
		);

		constexpr bool bShowMannequin = true;
		if (bShowMannequin)
		{
			UStaticMeshComponent* MannequinComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			MannequinComponent->SetStaticMesh(MannequinMesh);

			InOutParams.ManagedResources.Add(MannequinComponent);
			InOutParams.Scene->AddComponent(MannequinComponent, FTransform(FVector(-Bounds.BoxExtent.X * 2.0, 0, 0)));
		}

		InOutParams.Scene->SetFloorVisibility(true);
		InOutParams.Scene->SetFloorOffset(1.0f);

		InOutParams.FocusBounds = FBoxSphereBounds(Bounds.Origin, Bounds.BoxExtent, Bounds.SphereRadius);
	};
}

void FPCGMegaPlantDataVisualization::MeshRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams,
                                                  FBoxSphereBounds& OutBounds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantDataVisualization::MeshRenderer);

	TArray<UMaterialInterface*> Materials;
	
	if (InCollection.HasAttribute("MaterialPath", FGeometryCollection::MaterialGroup))
	{
		const TManagedArray<FString>& MaterialPaths = InCollection.GetAttribute<FString>("MaterialPath", FGeometryCollection::MaterialGroup);
		for (const FString& MaterialPath : MaterialPaths.GetConstArray())
		{
			Materials.Add(LoadObject<UMaterialInterface>(nullptr, MaterialPath));
		}
	}

	UE::Geometry::FGeometryCollectionToDynamicMeshes Converter;
	Converter.Init(InCollection, {});
	for (const auto& MeshInfo : Converter.Meshes)
	{
		FDynamicMesh3* DynamicMesh = MeshInfo.Mesh.Get();
		if (DynamicMesh->VertexCount())
		{
			TObjectPtr<UDynamicMeshComponent> DynamicMeshComponent = NewObject<UDynamicMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			DynamicMeshComponent->SetMesh(MoveTemp(*DynamicMesh));
			DynamicMeshComponent->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
			DynamicMeshComponent->ConfigureMaterialSet(Materials);
			DynamicMeshComponent->UpdateBounds();

			InOutParams.ManagedResources.Add(DynamicMeshComponent);
			InOutParams.Scene->AddComponent(DynamicMeshComponent, FTransform::Identity);

			OutBounds = OutBounds + DynamicMeshComponent->CalcLocalBounds();
		}
	}
}

void FPCGMegaPlantDataVisualization::SkeletonRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams,
                                                      FBoxSphereBounds& OutBounds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantDataVisualization::SkeletonRenderer);

	const TObjectPtr<UMegaPlantSkeletonVisualizerComponent> VisualizerComponent = NewObject<UMegaPlantSkeletonVisualizerComponent>(
		GetTransientPackage(), NAME_None, RF_Transient);
	VisualizerComponent->SetCollection(&InCollection);
	VisualizerComponent->UpdateBounds();

	InOutParams.ManagedResources.Add(VisualizerComponent);
	InOutParams.Scene->AddComponent(VisualizerComponent, FTransform::Identity);

	OutBounds = OutBounds + VisualizerComponent->CalcLocalBounds();
}

void FPCGMegaPlantDataVisualization::FoliageRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams,
                                                     FBoxSphereBounds& OutBounds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantDataVisualization::FoliageRenderer);

	MegaPlants::Facades::FFoliageFacade FoliageFacade(InCollection);

	auto OnComponentCreated = [&InOutParams](UMeshComponent* InInstancedComponent)
	{
		InOutParams.ManagedResources.Add(InInstancedComponent);
		InInstancedComponent->RegisterComponentWithWorld(InOutParams.Scene->GetWorld());
		InOutParams.Scene->AddComponent(InInstancedComponent, FTransform::Identity);
	};

	TMap<FString, TObjectPtr<UMeshComponent>> OutInstancedComponentMap;

	MegaPlants::Utilities::AddFoliageInstances(FoliageFacade, nullptr,
	                                           MegaPlants::Utilities::FFoliageComponentCreatedCallback::CreateLambda(OnComponentCreated),
	                                           OutInstancedComponentMap);
}

void FPCGMegaPlantDataVisualization::BonesRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams,
	FBoxSphereBounds& OutBounds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPCGMegaPlantDataVisualization::BonesRenderer);

	const TObjectPtr<UMegaPlantBoneComponent> BoneComponent = NewObject<UMegaPlantBoneComponent>(
		GetTransientPackage(), NAME_None, RF_Transient);
	BoneComponent->SetCollection(&InCollection);
	BoneComponent->UpdateBounds();

	InOutParams.ManagedResources.Add(BoneComponent);
	InOutParams.Scene->AddComponent(BoneComponent, FTransform::Identity);

	FString InTextToDraw = FString::Format(TEXT("{0} Bones"),{BoneComponent->GetBoneCount()});
	const FVector3f& Pos = (FVector3f::ForwardVector * 100);

	DrawDebugString(BoneComponent->GetWorld(), FVector::Zero(), InTextToDraw);
	
	TObjectPtr<UTextRenderComponent> Component = NewObject<UTextRenderComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetText(FText::FromString(InTextToDraw));
	Component->SetTextRenderColor(FColor::Blue);
	Component->SetWorldSize(40);
	Component->SetGenerateOverlapEvents(false);
						
	InOutParams.ManagedResources.Add(Component);
	FTransform TextTransform = FTransform(FVector(Pos.X, Pos.Y, Pos.Z));
	FRotator TextRotator = FRotator(0,90,0);
	TextTransform.SetRotation(TextRotator.Quaternion());
	InOutParams.Scene->AddComponent(Component, TextTransform);

	OutBounds = OutBounds + BoneComponent->CalcLocalBounds();
}

#undef LOCTEXT_NAMESPACE
