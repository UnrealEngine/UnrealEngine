// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVDataVisualization.h"

#include "AdvancedPreviewScene.h"
#include "EditorViewportClient.h"
#include "GeometryCollectionToDynamicMesh.h"
#include "PCGComponent.h"
#include "PCGContext.h"
#include "PCGDataVisualization.h"
#include "PCGEditorSettings.h"
#include "PlanarCut.h"
#include "PVBoneComponent.h"
#include "PVEditorSettings.h"

#include "Components/DynamicMeshComponent.h"
#include "Components/LineBatchComponent.h"
#include "Components/TextRenderComponent.h"

#include "DataTypes/PVData.h"

#include "DebugVisualization/PVDebugVisualizer.h"

#include "Facades/PVFoliageFacade.h"

#include "GeometryCollection/GeometryCollectionObject.h"

#include "Helpers/PVUtilities.h"

#include "Nodes/PVBaseSettings.h"

#include "Visualizations/PVSkeletonVisualizerComponent.h"

#define LOCTEXT_NAMESPACE "PCGManagedArrayCollectionDataVisualization"

class UPVBoneComponent;

DEFINE_LOG_CATEGORY(LogProceduralVegetationDataVisualization);

FPVDataVisualization::FPVDataVisualization()
{
	RegisterVisualizations();
}

void FPVDataVisualization::RegisterVisualizations()
{
	RenderMap.Add(EPVRenderType::Skeleton, FPVRenderCallback::CreateRaw(this, &FPVDataVisualization::SkeletonRenderer));
	RenderMap.Add(EPVRenderType::Mesh, FPVRenderCallback::CreateRaw(this, &FPVDataVisualization::MeshRenderer));
	RenderMap.Add(EPVRenderType::Foliage, FPVRenderCallback::CreateRaw(this, &FPVDataVisualization::FoliageRenderer));
	RenderMap.Add(EPVRenderType::Bones, FPVRenderCallback::CreateRaw(this, &FPVDataVisualization::BonesRenderer));
}

void FPVDataVisualization::ExecuteDebugDisplay(FPCGContext* Context, const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data,
                                                         AActor* TargetActor) const
{
	return;
}

FPCGSetupSceneFunc FPVDataVisualization::GetViewportSetupFunc(const UPCGSettingsInterface* SettingsInterface, const UPCGData* Data) const
{
	return [this, WeakData=TWeakObjectPtr<const UPVData>(Cast<UPVData>(Data)), WeakSettings = TWeakObjectPtr<const UPVBaseSettings>(Cast<UPVBaseSettings>(SettingsInterface))](
		FPCGSceneSetupParams& InOutParams)
	{
		check(InOutParams.Scene);

		if (!WeakData.IsValid())
		{
			UE_LOG(LogProceduralVegetationDataVisualization, Error, TEXT("Failed to setup data viewport, the data was lost or invalid."));
			return;
		}
			
		InOutParams.EditorViewportClient->SetRealtime(true);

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

		InOutParams.Scene->SetFloorVisibility(true);
		InOutParams.Scene->SetFloorOffset(1.0f);
			
		UPCGEditorSettings* PCGEditorSettings = GetMutableDefault<UPCGEditorSettings>();

		if (PCGEditorSettings && WeakSettings.IsValid())
		{
			PCGEditorSettings->bAutoFocusViewport = WeakSettings->bAutoFocusViewport;
		}
			
		const FManagedArrayCollection& Collection = WeakData->GetCollection();

		FBoxSphereBounds Bounds(ForceInit);

		for (const EPVRenderType& RenderType : WeakData->GetRenderType())
		{
			if (RenderMap.Contains(RenderType))
			{
				InOutParams.Scene->GetLineBatcher()->Flush();
				RenderMap[RenderType].Execute(Collection, InOutParams, Bounds);
			}
		}

		if (GetDefault<UPVEditorSettings>()->bShowMannequin)
		{
			UStaticMesh* MannequinMesh = LoadObject<UStaticMesh>(
				nullptr,
				TEXT("/ProceduralVegetationEditor/Mannequin/Viewport_Mannequin_T_Pose.Viewport_Mannequin_T_Pose")
			);
			UStaticMeshComponent* MannequinComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			MannequinComponent->SetStaticMesh(MannequinMesh);
			FBoxSphereBounds MannequinBounds = MannequinComponent->CalcLocalBounds();

			InOutParams.ManagedResources.Add(MannequinComponent);
			InOutParams.Scene->AddComponent(
				MannequinComponent,
				FTransform(FVector((-Bounds.BoxExtent.X - MannequinBounds.BoxExtent.X) * 1.5f, 0, 0))
			);
		}

		if (PV::Utilities::DebugModeEnabled())
		{
			if (WeakSettings.IsValid() && WeakSettings->bDebug)
			{
				FPVDebugVisualizer::Draw(WeakData.Get(), InOutParams);
			}
		}

		InOutParams.FocusBounds = FBoxSphereBounds(Bounds.Origin, Bounds.BoxExtent, Bounds.SphereRadius);
	};
}

void FPVDataVisualization::MeshRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams,
                                                  FBoxSphereBounds& OutBounds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVDataVisualization::MeshRenderer);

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

void FPVDataVisualization::SkeletonRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams,
                                                      FBoxSphereBounds& OutBounds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVDataVisualization::SkeletonRenderer);

	const TObjectPtr<UPVSkeletonVisualizerComponent> VisualizerComponent = NewObject<UPVSkeletonVisualizerComponent>(
		GetTransientPackage(), NAME_None, RF_Transient);
	VisualizerComponent->SetCollection(&InCollection);
	VisualizerComponent->UpdateBounds();

	InOutParams.ManagedResources.Add(VisualizerComponent);
	InOutParams.Scene->AddComponent(VisualizerComponent, FTransform::Identity);

	OutBounds = OutBounds + VisualizerComponent->CalcLocalBounds();
}

void FPVDataVisualization::FoliageRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams,
                                                     FBoxSphereBounds& OutBounds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVDataVisualization::FoliageRenderer);

	PV::Facades::FFoliageFacade FoliageFacade(InCollection);

	auto OnComponentCreated = [&InOutParams](UMeshComponent* InInstancedComponent)
	{
		InOutParams.ManagedResources.Add(InInstancedComponent);
		InInstancedComponent->RegisterComponentWithWorld(InOutParams.Scene->GetWorld());
		InOutParams.Scene->AddComponent(InInstancedComponent, FTransform::Identity);
	};

	TMap<FString, TObjectPtr<UMeshComponent>> OutInstancedComponentMap;

	PV::Utilities::AddFoliageInstances(FoliageFacade, nullptr,
	                                           PV::Utilities::FFoliageComponentCreatedCallback::CreateLambda(OnComponentCreated),
	                                           OutInstancedComponentMap);
}

void FPVDataVisualization::BonesRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams,
	FBoxSphereBounds& OutBounds)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FPVDataVisualization::BonesRenderer);

	const TObjectPtr<UPVBoneComponent> BoneComponent = NewObject<UPVBoneComponent>(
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
