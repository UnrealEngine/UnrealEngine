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
#include "Components/DynamicMeshComponent.h"
#include "Components/LineBatchComponent.h"
#include "Components/TextRenderComponent.h"
#include "DataTypes/PVData.h"
#include "DebugVisualization/PVDebugVisualizer.h"
#include "Facades/PVFoliageFacade.h"
#include "GeometryCollection/GeometryCollectionObject.h"
#include "Helpers/PVUtilities.h"
#include "Nodes/PVBaseSettings.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Visualizations/PVSkeletonVisualizerComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Materials/Material.h"

#define LOCTEXT_NAMESPACE "PCGManagedArrayCollectionDataVisualization"

class UPVBoneComponent;

DEFINE_LOG_CATEGORY(LogProceduralVegetationDataVisualization);

FPVDataVisualization::FPVDataVisualization()
{
	RegisterVisualizations();
}

void FPVDataVisualization::RegisterVisualizations()
{
	RenderMap.Add(EPVRenderType::PointData, FPVRenderCallback::CreateRaw(this, &FPVDataVisualization::SkeletonRenderer));
	RenderMap.Add(EPVRenderType::Mesh, FPVRenderCallback::CreateRaw(this, &FPVDataVisualization::MeshRenderer));
	RenderMap.Add(EPVRenderType::Foliage, FPVRenderCallback::CreateRaw(this, &FPVDataVisualization::FoliageRenderer));
	RenderMap.Add(EPVRenderType::Bones, FPVRenderCallback::CreateRaw(this, &FPVDataVisualization::BonesRenderer));
	RenderMap.Add(EPVRenderType::FoliageGrid, FPVRenderCallback::CreateRaw(this, &FPVDataVisualization::FoliageGridRenderer));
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

		for (const EPVRenderType& RenderType : WeakSettings->GetCurrentRenderTypes())
		{
			if (RenderMap.Contains(RenderType))
			{
				InOutParams.Scene->GetLineBatcher()->Flush();
				RenderMap[RenderType].Execute(Collection, InOutParams, Bounds);
			}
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

	for (const auto& [FoliageName , Component] : OutInstancedComponentMap)
	{
		OutBounds = OutBounds + Component->CalcLocalBounds();
	}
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

int32 GetMeshTriangles(const FString FoliagePath)
{
	UStaticMesh* StaticFoliageMesh = LoadObject<UStaticMesh>(nullptr, *FoliagePath);
	USkeletalMesh* SkeletalFoliageMesh = LoadObject<USkeletalMesh>(nullptr, *FoliagePath);

	if (StaticFoliageMesh)
	{
		return StaticFoliageMesh->GetNumTriangles(0);
	}
	else
	{
		int32 NumTriangles = 0;
		FSkeletalMeshRenderData* SkelMeshRenderData = SkeletalFoliageMesh->GetResourceForRendering();
		if (SkelMeshRenderData && SkelMeshRenderData->LODRenderData.Num() > 0)
		{
			const FSkeletalMeshLODRenderData& LODData = SkelMeshRenderData->LODRenderData[0];
			NumTriangles = LODData.GetTotalFaces();
		}

		return NumTriangles;
	}
	
}

void FPVDataVisualization::FoliageGridRenderer(const FManagedArrayCollection& InCollection, FPCGSceneSetupParams& InOutParams,
	FBoxSphereBounds& OutBounds)
{
	PV::Facades::FFoliageFacade FoliageFacade(InCollection);

	const int FoliageNum = FoliageFacade.NumFoliageNames();

	FBox MaxFoliageBounds;
	float MaxFoliageVolume = std::numeric_limits<double>::lowest();
	int ValidFoliageEntries = 0;
	
	for (int32 FoliageNameIndex = 0; FoliageNameIndex < FoliageNum; ++FoliageNameIndex)
	{
		FString FoliageName = FoliageFacade.GetFoliageName(FoliageNameIndex);

		if (UStaticMesh* StaticFoliageMesh = LoadObject<UStaticMesh>(nullptr, *FoliageName))
		{
			FBox BoundingBox = StaticFoliageMesh->GetBoundingBox();

			if (BoundingBox.IsValid)
			{
				if (BoundingBox.GetVolume() > MaxFoliageVolume)
				{
					MaxFoliageVolume = BoundingBox.GetVolume();
					MaxFoliageBounds = BoundingBox;
				}
			}

			ValidFoliageEntries++;
		}
		else if (USkeletalMesh* SkeletalFoliageMesh = LoadObject<USkeletalMesh>(nullptr, *FoliageName))
		{
			FBox BoundingBox = SkeletalFoliageMesh->GetBounds().GetBox();

			if (BoundingBox.IsValid)
			{
				if (BoundingBox.GetVolume() > MaxFoliageVolume)
				{
					MaxFoliageVolume = BoundingBox.GetVolume();
					MaxFoliageBounds = BoundingBox;
				}
			}

			ValidFoliageEntries++;
		}
	}

	FName FoliageName = NAME_None;
	const FVector FoliageEntryBounds = MaxFoliageBounds.GetSize();
	const float FoliageHorizontalPadding = 100;
	const float FoliageVericalPadding = 50;
	const float TextItemPadding = 1.1f;
	const float BackgroundHorizontalPadding = 0.1f;
	const float BackgroundVerticalPadding = 0.05f;
	
	FVector FoliageHorizontalSize = (FoliageEntryBounds + FoliageHorizontalPadding) * FVector::RightVector ;
	FVector FoliageVerticalSize = (FoliageEntryBounds + FoliageVericalPadding) * FVector::UpVector;
	FVector TotalHorizontalSize = ValidFoliageEntries/2.0f * FoliageHorizontalSize;

	FVector FoliagePosOffset = FVector::ZeroVector - TotalHorizontalSize;
	FVector FoliagePos = FoliagePosOffset;

	UStaticMesh* TextBackgroundMesh = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane"));
	UMaterial* BackgroundMat = LoadObject<UMaterial>(nullptr, TEXT("/ProceduralVegetationEditor/Materials/TextBackgroundMat.TextBackgroundMat"));

	check(BackgroundMat && TextBackgroundMesh);
	
	for (int32 FoliageNameIndex = 0; FoliageNameIndex < FoliageNum; ++FoliageNameIndex)
	{
		FString FoliagePath = FoliageFacade.GetFoliageName(FoliageNameIndex);

		UStaticMesh* StaticFoliageMesh = LoadObject<UStaticMesh>(nullptr, *FoliagePath);
		USkeletalMesh* SkeletalFoliageMesh = LoadObject<USkeletalMesh>(nullptr, *FoliagePath);

		const bool bHasValidMesh = StaticFoliageMesh || SkeletalFoliageMesh; 
		
		if (bHasValidMesh)
		{
			FoliagePos += FoliageHorizontalSize;
			FoliageName = StaticFoliageMesh != nullptr ? StaticFoliageMesh->GetFName() : SkeletalFoliageMesh->GetFName();
			
			FText TriCount = FText::AsNumber(GetMeshTriangles(FoliagePath));
			FString InTextToDraw = FString::Format(TEXT("Name: {0}\nTriangles:{1}"),{FoliageName.ToString(), TriCount.ToString()});

			TObjectPtr<UTextRenderComponent> TextRenderComponent = NewObject<UTextRenderComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			TextRenderComponent->SetText(FText::FromString(InTextToDraw));
			TextRenderComponent->SetTextRenderColor(FColor::Black);
			TextRenderComponent->SetWorldSize(10);
			TextRenderComponent->SetGenerateOverlapEvents(false);

			FVector TextPos = FoliagePos;
			TextPos += FoliageVerticalSize * TextItemPadding;
			TextPos += FoliageHorizontalSize/2.0f - FoliageHorizontalSize/4.0f;

			FTransform TextTransform = FTransform(FVector(TextPos));
			
			InOutParams.ManagedResources.Add(TextRenderComponent);
			InOutParams.Scene->AddComponent(TextRenderComponent, TextTransform);

			OutBounds = OutBounds + TextRenderComponent->CalcBounds(TextTransform);

			if (TextBackgroundMesh && BackgroundMat)
			{
				UStaticMeshComponent* TextBackgroundMeshComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
				TextBackgroundMeshComponent->SetStaticMesh(TextBackgroundMesh);
				TextBackgroundMeshComponent->SetMaterial(0, BackgroundMat);

				auto TextBackgroundBounds = TextBackgroundMeshComponent->CalcBounds(FTransform::Identity);

				float TextBackgroundScale = FoliageHorizontalSize.Y/TextBackgroundBounds.BoxExtent.Y;
				TextBackgroundScale /= 2;

				FVector BackgroundPos = TextPos + FVector::BackwardVector * 0.1;
				BackgroundPos -= FoliageHorizontalSize/2.0f;
				BackgroundPos += FoliageHorizontalSize * BackgroundHorizontalPadding;
				BackgroundPos += FoliageVerticalSize * BackgroundVerticalPadding;
			
				FTransform TextBackgroundTransform = FTransform(BackgroundPos);
				FRotator TextRotator = FRotator(270,0,0);
				TextBackgroundTransform.SetRotation(TextRotator.Quaternion());
				TextBackgroundTransform.SetScale3D(FVector(0.4, TextBackgroundScale, 1));
			
				InOutParams.ManagedResources.Add(TextBackgroundMeshComponent);
				InOutParams.Scene->AddComponent(
					TextBackgroundMeshComponent,
					FTransform(TextBackgroundTransform)
				);
			}
		}
		
		if(StaticFoliageMesh)
		{
			TObjectPtr<UStaticMeshComponent> MeshComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			MeshComponent->SetStaticMesh(StaticFoliageMesh);
			MeshComponent->UpdateBounds();

			InOutParams.ManagedResources.Add(MeshComponent);
			InOutParams.Scene->AddComponent(MeshComponent, FTransform(FoliagePos));

			OutBounds = OutBounds + MeshComponent->CalcBounds(FTransform(FoliagePos));
		}
		else if(SkeletalFoliageMesh)
		{	
			TObjectPtr<USkeletalMeshComponent> MeshComponent = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			MeshComponent->SetSkeletalMesh(SkeletalFoliageMesh);
			MeshComponent->UpdateBounds();

			InOutParams.ManagedResources.Add(MeshComponent);
			InOutParams.Scene->AddComponent(MeshComponent, FTransform(FoliagePos));

			OutBounds = OutBounds + MeshComponent->CalcBounds(FTransform(FoliagePos));
		}
	}
}

#undef LOCTEXT_NAMESPACE
