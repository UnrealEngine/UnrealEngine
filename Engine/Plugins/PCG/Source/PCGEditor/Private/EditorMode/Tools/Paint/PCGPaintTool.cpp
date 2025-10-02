// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Paint/PCGPaintTool.h"
#include "Data/PCGPointArrayData.h"
#include "Data/Tool/PCGToolPointData.h"
#include "EditorMode/PCGEdModeStyle.h"
#include "EditorMode/Tools/Gizmos/PCGGizmos.h"
#include "Helpers/PCGHelpers.h"

#include "InteractiveGizmoManager.h"
#include "InteractiveToolManager.h"
#include "LandscapeComponent.h"
#include "ToolTargetManager.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "ToolTargets/PrimitiveComponentToolTarget.h"
#include "BaseBehaviors/TwoAxisPropertyEditBehavior.h"
#include "PreviewMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MaterialEditingLibrary.h"
#include "BaseBehaviors/MouseWheelBehavior.h"
#include "Generators/MinimalBoxMeshGenerator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGPaintTool)

#define LOCTEXT_NAMESPACE "UPCGPaintTool"

namespace PCGPaintTool::Constants
{
	const FText ToolDisplayName = LOCTEXT("ToolName", "PaintTool");
	const FName ToolTag = "PaintTool";
	const FText ToolDescription = LOCTEXT("DisplayMessage", "Draw points onto a surface and let the PCG graph process them.");
}

UPCGInteractiveToolSettings_PaintTool::UPCGInteractiveToolSettings_PaintTool()
{
	TInstancedStruct<FPCGRaycastFilterRule_Landscape> LandscapeRule = TInstancedStruct<FPCGRaycastFilterRule_Landscape>::Make();
	TInstancedStruct<FPCGRaycastFilterRule_Meshes> MeshesRule = TInstancedStruct<FPCGRaycastFilterRule_Meshes>::Make();
	TInstancedStruct<FPCGRaycastFilterRule_IgnorePCGGeneratedComponents> IgnorePCGGeneratedComponentsRule = TInstancedStruct<FPCGRaycastFilterRule_IgnorePCGGeneratedComponents>::Make();
	RaycastRuleCollection.RaycastRules.Add(LandscapeRule);
	RaycastRuleCollection.RaycastRules.Add(MeshesRule);
	RaycastRuleCollection.RaycastRules.Add(IgnorePCGGeneratedComponentsRule);
} 

FName UPCGInteractiveToolSettings_PaintTool::StaticGetToolTag()
{
	return PCGPaintTool::Constants::ToolTag;
}

FName UPCGInteractiveToolSettings_PaintTool::GetToolTag() const
{
	return StaticGetToolTag();
}

const UScriptStruct* UPCGInteractiveToolSettings_PaintTool::GetWorkingDataType() const
{
	return FPCGInteractiveToolWorkingData_PointArrayData::StaticStruct();
}

void UPCGInteractiveToolSettings_PaintTool::RegisterPropertyWatchers()
{
	Super::RegisterPropertyWatchers();

	WatchProperty(MinPointSpacing, [this](double InValue)
	{
		CachedMinPointSpacingSquared = InValue * InValue;		
	});
}

void UPCGPaintTool::Setup()
{
	PropertyClass = UPCGEdModeBrushBase::StaticClass();
	
	ToolSettings->WatchProperty(ToolSettings->BrushMode, [this](EPCGBrushMode InBrushMode)
	{
		if (UPCGVolumetricBrushStampIndicator* TypedBrushStampIndicator = Cast<UPCGVolumetricBrushStampIndicator>(BrushStampIndicator))
		{
			TypedBrushStampIndicator->SetBrushMode(InBrushMode);
		}
	});
	
	AddToolPropertySource(ToolSettings);

	AActor* TargetActor = Cast<UPrimitiveComponentToolTarget>(GetTarget())->GetOwnerActor();

	if(ToolSettings->GeneratedResources.SpawnedActor.IsValid())
	{
		ToolSettings->GeneratedResources.SpawnedActor->SetActorLocation(TargetActor->GetActorLocation());
	}
	
	CachedRayParams =
	{
		.World = GetWorld(),
		.FilterRuleCollection = &ToolSettings->RaycastRuleCollection
	};

	MouseWheelInputBehavior = NewObject<UMouseWheelInputBehavior>();
	MouseWheelInputBehavior->Initialize(this);
	AddInputBehavior(MouseWheelInputBehavior);
	
	Super::Setup();	
}

void UPCGPaintTool::Shutdown(EToolShutdownType ShutdownType)
{
	UE::PCG::EditorMode::Tool::Shutdown(this, ShutdownType);
	
	Super::Shutdown(ShutdownType);
}

bool UPCGPaintTool::HasAccept() const
{
	return true;
}

bool UPCGPaintTool::CanAccept() const
{
	return true;
}

bool UPCGPaintTool::HasCancel() const
{
	return true;
}

void UPCGPaintTool::OnTick(float DeltaTime)
{
	Super::OnTick(DeltaTime);

	bool bShiftPressedThisTick = GetShiftToggle();

	if(bShiftPressedThisTick != bShiftPressedLastTick)
	{
		if(UPCGVolumetricBrushStampIndicator* VolumetricStampIndicator = Cast<UPCGVolumetricBrushStampIndicator>(BrushStampIndicator))
		{
			if(UMaterialInstanceDynamic* Instance = Cast<UMaterialInstanceDynamic>(VolumetricStampIndicator->GetPreviewMesh()->GetActiveMaterial()))
			{
				if(bShiftPressedThisTick)
				{
					Instance->SetVectorParameterValue("IndicatorColor", FLinearColor::Red);
				}
				else
				{
					FLinearColor DefaultColor;
					Instance->GetVectorParameterDefaultValue(FName("IndicatorColor"), DefaultColor);
					Instance->SetVectorParameterValue("IndicatorColor", DefaultColor);
				}
			}
		}
	}

	bShiftPressedLastTick = bShiftPressedThisTick;
}

bool UPCGPaintTool::HitTest(const FRay& Ray, FHitResult& OutHit)
{
	using namespace UE::PCG::EditorMode::Scene;
	if (TOptional<FHitResult> Result = TraceToNearestObject(Ray, CachedRayParams))
	{
		OutHit = Result.GetValue();
		return Result->bBlockingHit;
	}

	return false;
}

void UPCGPaintTool::OnClickPress(const FInputDeviceRay& PressPos)
{
	Super::OnClickPress(PressPos);

	// Reset the last point transform on a new click
	ToolSettings->LastPointTransform.Reset();

	if(GetShiftToggle())
	{
		TryDeletePointsFromBrush();
	}
	else
	{
		AddSinglePointFromBrush();
	}
}

void UPCGPaintTool::OnUpdateDrag(const FRay& Ray)
{
	Super::OnUpdateDrag(Ray);

	if (GetShiftToggle())
	{
		TryDeletePointsFromBrush();
	}
	else
	{
		// If we added a point in one continuous operation, respect the min distance for the next point 
		if (ToolSettings->LastPointTransform.IsSet())
		{
			if (FVector::DistSquared(LastBrushStamp.WorldPosition, ToolSettings->LastPointTransform.GetValue().GetLocation()) >= ToolSettings->CachedMinPointSpacingSquared)
			{
				AddSinglePointFromBrush();
			}		
		}
		else
		{
			AddSinglePointFromBrush();
		}
	}
}

FInputRayHit UPCGPaintTool::ShouldRespondToMouseWheel(const FInputDeviceRay& CurrentPos)
{
	FInputRayHit Result;
	Result.bHit = true;

	return Result;
}

void UPCGPaintTool::OnMouseWheelScrollUp(const FInputDeviceRay& CurrentPos)
{
	if (UPCGVolumetricBrushStampIndicator* TypedBrushStampIndicator = Cast<UPCGVolumetricBrushStampIndicator>(BrushStampIndicator))
	{
		TypedBrushStampIndicator->AddYawRotation(ToolSettings->RotateYawStepSize);
	}
}

void UPCGPaintTool::OnMouseWheelScrollDown(const FInputDeviceRay& CurrentPos)
{
	if (UPCGVolumetricBrushStampIndicator* TypedBrushStampIndicator = Cast<UPCGVolumetricBrushStampIndicator>(BrushStampIndicator))
	{
		TypedBrushStampIndicator->AddYawRotation(-ToolSettings->RotateYawStepSize);
	}
}

void UPCGPaintTool::SetupBrushStampIndicator()
{
	if (!BrushStampIndicator)
	{
		GetToolManager()->GetPairedGizmoManager()->RegisterGizmoType(UE::PCG::EditorMode::Gizmos::Constants::BrushIdentifier_VolumetricBox, NewObject<UVolumetricBoxBrushStampIndicatorBuilder>());
		BrushStampIndicator = GetToolManager()->GetPairedGizmoManager()->CreateGizmo<UPCGVolumetricBrushStampIndicator>(UE::PCG::EditorMode::Gizmos::Constants::BrushIdentifier_VolumetricBox, FString(), this);
		if (UPCGVolumetricBrushStampIndicator* VolumetricBrushIndicator = Cast<UPCGVolumetricBrushStampIndicator>(BrushStampIndicator))
		{
			VolumetricBrushIndicator->SetBrushMode(ToolSettings->BrushMode);
			VolumetricBrushIndicator->MakeBrushIndicatorMesh(this, GetTargetWorld());
		}
	}
}

void UPCGPaintTool::UpdateBrushStampIndicator()
{
	if (BrushStampIndicator)
	{
		if (BrushEditBehavior.IsValid())
		{
			FLinearColor NewColor;
			if(BrushEditBehavior->IsEditing())
			{
				NewColor = FLinearColor::White;
			}
			else
			{
				if(GetShiftToggle())
				{
					NewColor = FLinearColor::Red;
				}
				else
				{
					NewColor = FLinearColor::Green;
				}
			}
			
			BrushStampIndicator->LineColor = NewColor;	
		}
		
		BrushStampIndicator->Update(BrushProperties->BrushRadius, LastBrushStamp.WorldPosition, LastBrushStamp.WorldNormal, BrushProperties->BrushFalloffAmount, BrushProperties->BrushStrength);
	}
}

void UPCGPaintTool::ShutdownBrushStampIndicator()
{
	if (BrushStampIndicator)
	{		
		GetToolManager()->GetPairedGizmoManager()->DestroyGizmo(BrushStampIndicator);
		BrushStampIndicator = nullptr;
		GetToolManager()->GetPairedGizmoManager()->DeregisterGizmoType(UE::PCG::EditorMode::Gizmos::Constants::BrushIdentifier_VolumetricBox);
	}
}

void UPCGPaintTool::RestartBrushStampIndicator()
{
	ShutdownBrushStampIndicator();
	SetupBrushStampIndicator();
}

double UPCGPaintTool::EstimateMaximumTargetDimension()
{
	// 400 will mean brush radius at default Brush Size 0.25 will be 50, meaning 1m in diameter 
	return 400.f;
}

void UPCGPaintTool::AddSinglePointFromBrush()
{
	UPCGPointArrayData* PointData = ToolSettings->GetTypedWorkingData<FPCGInteractiveToolWorkingData_PointArrayData>(ToolSettings->DataInstance)->GetPointArrayData();

	// If the current layer doesn't exist anymore (from the graph), it's possible the working data has been changed/removed.
	// @todo_pcg: Preferably this should get caught when the graph changes.
	if (!PointData)
	{
		return;
	}

	TOptional<FRotator> BrushRotator;
	if (UPCGVolumetricBrushStampIndicator* TypedBrushStampIndicator = Cast<UPCGVolumetricBrushStampIndicator>(BrushStampIndicator))
	{
		BrushRotator = TypedBrushStampIndicator->GetPreviewMesh()->GetActor()->GetActorRotation();
	}
	
	const FTransform PointTransform = FTransform(BrushRotator.Get(FRotator::ZeroRotator), LastBrushStamp.WorldPosition);
	
	const int32 PointIndex = PointData->GetNumPoints();
	PointData->SetNumPoints(PointIndex + 1);
	
	// Values to assign
	const float PointSteepness = 1.0f;
	const FVector& Position = PointTransform.GetLocation();
	const int32 PointSeed = PCGHelpers::ComputeSeed((int)Position.X, (int)Position.Y, (int)Position.Z);
	const FBox LocalBounds = FBox(FVector(-CurrentBrushRadius), FVector(CurrentBrushRadius));
	const FVector PointBoundsMin = LocalBounds.Min;
	const FVector PointBoundsMax = LocalBounds.Max;
	const int64 PointMetadataEntry = PointData->Metadata->AddEntry();

	// SteepnessRange - Initialize and Allocate if needed 
	const TConstPCGValueRange<float> ConstSteepnessRange = PointData->GetConstSteepnessValueRange();
	TOptional<const float> SteepnessSingleValue = ConstSteepnessRange.GetSingleValue();
	const bool bAllocateSteepness = SteepnessSingleValue.IsSet() && SteepnessSingleValue.GetValue() != PointSteepness;
	TPCGValueRange<float> SteepnessRange = PointData->GetSteepnessValueRange(bAllocateSteepness);
	
	// TransformRange - Initialize and Allocate if needed 
	const TConstPCGValueRange<FTransform> ConstTransformRange = PointData->GetConstTransformValueRange();
	TOptional<const FTransform> TransformSingleValue = ConstTransformRange.GetSingleValue();
	const bool bAllocateTransform = TransformSingleValue.IsSet() && !TransformSingleValue.GetValue().Equals(PointTransform);
	TPCGValueRange<FTransform> TransformRange = PointData->GetTransformValueRange(bAllocateTransform);

	// SeedRange - Initialize and Allocate if needed 
	const TConstPCGValueRange<int32> ConstSeedRange = PointData->GetConstSeedValueRange();
	TOptional<const int32> SeedSingleValue = ConstSeedRange.GetSingleValue();
	const bool bAllocateSeed = SeedSingleValue.IsSet() && SeedSingleValue.GetValue() != PointSeed;
	TPCGValueRange<int32> SeedRange = PointData->GetSeedValueRange(bAllocateSeed);

	// BoundsMinRange - Initialize and Allocate if needed 
	const TConstPCGValueRange<FVector> ConstBoundsMinRange = PointData->GetConstBoundsMinValueRange();
	TOptional<const FVector> BoundsMinSingleValue = ConstBoundsMinRange.GetSingleValue();
	const bool bAllocateBoundsMin = BoundsMinSingleValue.IsSet() && BoundsMinSingleValue.GetValue() != PointBoundsMin;
	TPCGValueRange<FVector> BoundsMinRange = PointData->GetBoundsMinValueRange(bAllocateBoundsMin);
		
	// BoundsMaxRange - Initialize and Allocate if needed 
	const TConstPCGValueRange<FVector> ConstBoundsMaxRange = PointData->GetConstBoundsMaxValueRange();
	TOptional<const FVector> BoundsMaxSingleValue = ConstBoundsMaxRange.GetSingleValue();
	const bool bAllocateBoundsMax = BoundsMaxSingleValue.IsSet() && BoundsMaxSingleValue.GetValue() != PointBoundsMax;
	TPCGValueRange<FVector> BoundsMaxRange = PointData->GetBoundsMaxValueRange(bAllocateBoundsMax);

	// MetadataEntryRange - Initialize and Allocate if needed 
	const TConstPCGValueRange<int64> ConstMetadataEntryRange = PointData->GetConstMetadataEntryValueRange();
	TOptional<const int64> MetadataEntrySingleValue = ConstMetadataEntryRange.GetSingleValue();
	const bool bAllocateMetadataEntry = MetadataEntrySingleValue.IsSet() && MetadataEntrySingleValue.GetValue() != PointMetadataEntry;
	TPCGValueRange<int64> MetadataEntryRange = PointData->GetMetadataEntryValueRange(bAllocateMetadataEntry);

	// Assign values
	SteepnessRange[PointIndex] = PointSteepness;
	TransformRange[PointIndex] = PointTransform;
	SeedRange[PointIndex] = PointSeed;
	BoundsMinRange[PointIndex] = PointBoundsMin;
	BoundsMaxRange[PointIndex] = PointBoundsMax;
	MetadataEntryRange[PointIndex] = PointMetadataEntry;

	FPCGAttributeIdentifier BrushSizeAttributeIdentifier;
	BrushSizeAttributeIdentifier.Name = "BrushSize";
	BrushSizeAttributeIdentifier.MetadataDomain = PointData->Metadata->GetConstDefaultMetadataDomain()->GetDomainID();
	
	FPCGMetadataAttribute<float>* BrushSizeAttribute = PointData->Metadata->FindOrCreateAttribute(BrushSizeAttributeIdentifier, 100.f, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false, /*bOverwriteIfTypeMismatch=*/false);
	if (BrushSizeAttribute)
	{
		BrushSizeAttribute->SetValue(PointMetadataEntry, CurrentBrushRadius);
	}

	FPCGAttributeIdentifier FalloffAttributeIdentifier;
	FalloffAttributeIdentifier.Name = "BrushFalloff";
	FalloffAttributeIdentifier.MetadataDomain = PointData->Metadata->GetConstDefaultMetadataDomain()->GetDomainID();
	FPCGMetadataAttribute<float>* FalloffAttribute = PointData->Metadata->FindOrCreateAttribute(FalloffAttributeIdentifier, 100.f, /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false, /*bOverwriteIfTypeMismatch=*/false);
	if (FalloffAttribute)
	{
		FalloffAttribute->SetValue(PointMetadataEntry, BrushProperties->BrushFalloffAmount);
	}
	

	// @todo_pcg
	// Instead of using a queue on timer, can we put this on another thread? Direct broadcasting takes too much perf on tick, timed queue results in delays

	// GetToolData dynamically tracks the pointdata object and will rerun the graph when it changes
	// To avoid doing this on tick, we queue up the changes
	
	FPropertyChangedEvent EmptyPropertyChangedEvent(nullptr);
	if(UE::PCG::EditorMode::Tool::CVarCommitPropertyChangedEventOnTimer.GetValueOnAnyThread())
	{
		ToolSettings->PropertyChangedEventQueue.Add(PointData, EmptyPropertyChangedEvent);
	}
	else
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(PointData, EmptyPropertyChangedEvent);
	}

	ToolSettings->LastPointTransform = PointTransform;
}

void UPCGPaintTool::TryDeletePointsFromBrush()
{
	auto DeletePointsFromDataInstance = [this](FName DataInstanceName)
	{
		UPCGPointArrayData* PointData = ToolSettings->GetTypedWorkingData<FPCGInteractiveToolWorkingData_PointArrayData>(DataInstanceName)->GetPointArrayData();
		FSphere Sphere(LastBrushStamp.WorldPosition, CurrentBrushRadius);

		TArray<FTransform> Transforms = PointData->GetTransformsCopy();
		for(int32 Index = PointData->GetNumPoints() - 1; Index >= 0 ; --Index)
		{
			if(Sphere.IsInside(Transforms[Index].GetLocation()))
			{
				PointData->RemoveAt(Index);
			}
		}

		FPropertyChangedEvent EmptyPropertyChangedEvent(nullptr);
		if(UE::PCG::EditorMode::Tool::CVarCommitPropertyChangedEventOnTimer.GetValueOnAnyThread())
		{
			ToolSettings->PropertyChangedEventQueue.Add(PointData, EmptyPropertyChangedEvent);
		}
		else
		{
			FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(PointData, EmptyPropertyChangedEvent);
		}
	};
	
	if(ToolSettings->bErasePointsOfSelectedDataInstance)
	{
		DeletePointsFromDataInstance(ToolSettings->DataInstance);
	}
	else
	{
		for(const FName& DataInstanceName : ToolSettings->GetDataInstanceNamesForGraph())
		{
			DeletePointsFromDataInstance(DataInstanceName);
		}
	}
	
}

bool UPCGPaintToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return SceneState.TargetManager->CountSelectedAndTargetable(SceneState, GetTargetRequirements()) > 0;
}

UInteractiveTool* UPCGPaintToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UPCGPaintTool* NewTool = NewObject<UPCGPaintTool>(SceneState.ToolManager);
	
	NewTool->SetToolInfo(
	{
		.ToolDisplayName = PCGPaintTool::Constants::ToolDisplayName,
		.ToolDisplayMessage = PCGPaintTool::Constants::ToolDescription,
		.ToolIcon = FPCGEditorModeStyle::Get().GetBrush("PCGEditorMode.Tools.Paint")
	});

	UToolTarget* const Target = SceneState.TargetManager->BuildFirstSelectedTargetable(SceneState, GetTargetRequirements());
	NewTool->SetTarget(Target);
	NewTool->SetWorld(SceneState.World);

	if(UE::PCG::EditorMode::Tool::BuildTool(NewTool) == false)
	{
		return nullptr;
	}
	
	return NewTool;
}

const FToolTargetTypeRequirements& UPCGPaintToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(UPrimitiveComponentBackedTarget::StaticClass());
	return TypeRequirements;
}

#undef LOCTEXT_NAMESPACE
