// Copyright Epic Games, Inc. All Rights Reserved.

#include "PVDebugVisualizationBase.h"

#include "AdvancedPreviewScene.h"
#include "PVDataAttributeValueInterface.h"
#include "PVDebugVisualizer.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/TextRenderComponent.h"

#include "DataTypes/PVData.h"

#include "Engine/StaticMesh.h"

#include "UObject/Package.h"

#include "Visualizations/PVLineBatchComponent.h"

#define LOCTEXT_NAMESPACE "PVDebugVisualization"

DEFINE_LOG_CATEGORY(LogPVDebugVisualization);

void FPVDebugVisualizationBase::Draw(FVisualizerDrawContext& InContext)
{
	DrawPivotPoints(InContext);
	DrawAttributes(InContext);
}

void FPVDebugVisualizationBase::DrawPivotPoints(const FVisualizerDrawContext& InContext)
{
	const auto& Settings = InContext.VisualizationSettings;

	if (Settings.bShowAnchorPoints)
	{
		const TArray<FVector3f> Positions = GetPivotPositions(InContext.Collection);
	
		for (int32 i = 0; i < Positions.Num(); i++)
		{
			const FVector Pos(Positions[i]);
			AddDrawAsPoint(Pos, Settings.PointScale);
		}	
	}
}

void FPVDebugVisualizationBase::DrawAttributes(FVisualizerDrawContext& InContext)
{
	const auto& Collection = InContext.Collection;
	
	const auto& VisualizationSettings = InContext.VisualizationSettings;
	const FName AttributeName = VisualizationSettings.AttributeToFilter;
	const FName GroupName = VisualizationSettings.GetGroupToFilter();

	if (GroupName.IsNone() || AttributeName.IsNone())
	{
		return;
	}

	if (!Collection.HasAttribute(AttributeName, GroupName) || !Collection.HasGroup(GroupName))
	{
		return;
	}
	
	const FManagedArrayCollection::EArrayType AttributeType = Collection.GetAttributeType(AttributeName, GroupName);
	const FPVAttributeValuePtr AttributeValue = FPVAttributeValueInterface::Create(GroupName, AttributeName, AttributeType, Collection);

	if (!AttributeValue)
	{
		return;
	}

	const int32 NumElements = Collection.NumElements(GroupName);

	if (AttributeValue->IsScalar() || VisualizationSettings.VisualizationMode == EPVDebugValueVisualizationMode::Text)
	{
		const TArray<FText> TextValueArray = AttributeValue->ToText();
		check(TextValueArray.Num() == NumElements);
		
		for (int32 i = 0; i < NumElements; i++)
		{
			FVector3f OutPos;
			float OutScale;
			GetPivot(Collection, i, OutPos, OutScale);

			DrawAsText(InContext.SceneSetupParams, TextValueArray[i], OutPos, OutScale, VisualizationSettings.TextScale, VisualizationSettings.Color);
		}
	}
	else if (VisualizationSettings.VisualizationMode == EPVDebugValueVisualizationMode::Direction)
	{
		TObjectPtr<UPVLineBatchComponent> LineBatchComponent = GetOrCreateLineComponent(InContext.SceneSetupParams);

		if (AttributeType == FManagedArrayCollection::EArrayType::FFVectorArrayType)
		{
			const TArray<TArray<FVector>> VectorArrays = AttributeValue->ToVectorArrays();
			check(VectorArrays.Num() == NumElements);

			for (int32 i = 0; i < NumElements; i++)
			{
				FVector3f OutPos;
				float OutScale;
				GetPivot(Collection, i, OutPos, OutScale);

				for (int32 j = 0; j < VectorArrays[i].Num(); ++j)
				{
					const FVector& DirectionVector = VectorArrays[i][j];
					FVector StartPos(OutPos);
					FVector EndPos = StartPos + DirectionVector * VisualizationSettings.DirectionStrength;

					FColor DrawColor = FLinearColor::LerpUsingHSV(FLinearColor::Black, VisualizationSettings.Color.ReinterpretAsLinear(), j / (float)VectorArrays[i].Num()).ToFColor(true);
					DrawAsDirection(LineBatchComponent, StartPos, EndPos, DrawColor);
					DrawAsText(InContext.SceneSetupParams, FText::FromString(FString::Printf(TEXT("%d"), j)), FVector3f(EndPos), 0.f, VisualizationSettings.TextScale, DrawColor);
				}
			}
		}
		else
		{
			const TArray<FVector> Vectors = AttributeValue->ToVectors();
			check(Vectors.Num() == NumElements);

			for (int32 i = 0; i < NumElements; i++)
			{
				FVector3f OutPos;
				float OutScale;
				GetPivot(Collection, i, OutPos, OutScale);

				const FVector StartPos(OutPos);
				const FVector EndPos = StartPos + Vectors[i].GetSafeNormal() * VisualizationSettings.DirectionStrength;

				DrawAsDirection(LineBatchComponent, StartPos, EndPos, VisualizationSettings.Color);
			}
		}
	}
	else if (VisualizationSettings.VisualizationMode == EPVDebugValueVisualizationMode::Point)
	{
		const TArray<FVector> Vectors = AttributeValue->ToVectors();
		check(Vectors.Num() == NumElements);

		for (int32 i = 0; i < NumElements; i++)
		{
			AddDrawAsPoint(Vectors[i], VisualizationSettings.PointScale);
		}
	}	

	if (PointsToDraw.Num() > 0)
	{
		DrawAsPoint(GetOrCreatePointComponent(InContext.SceneSetupParams), PointsToDraw);
	}
}

void FPVDebugVisualizationBase::AddDrawAsPoint(const FVector& InPos, float PointScale)
{
	auto Transform = FTransform(InPos);
	Transform.SetScale3D(FVector(PointScale, PointScale, PointScale));

	PointsToDraw.Add(Transform);
}

void FPVDebugVisualizationBase::DrawAsText(FPCGSceneSetupParams& InOutParams, const FText& InTextToDraw, const FVector3f& InPos, float InScale, float TextSize, const FLinearColor& InColor)
{
	const FVector3f& Pos = InPos + (FVector3f::RightVector * -1 * InScale);

	TObjectPtr<UTextRenderComponent> Component = NewObject<UTextRenderComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	Component->SetText(InTextToDraw);
	Component->SetTextRenderColor(InColor.ToFColor(false));
	Component->SetWorldSize(TextSize);
	Component->SetGenerateOverlapEvents(false);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	
	InOutParams.ManagedResources.Add(Component);
	InOutParams.Scene->AddComponent(Component, FTransform(FVector(Pos.X, Pos.Y, Pos.Z)));
}

void FPVDebugVisualizationBase::DrawAsDirection(UPVLineBatchComponent* LineBatchComponent, const FVector& InStartPos, const FVector& InEndPos,
	const FLinearColor& InColor)
{
	check(LineBatchComponent)
	LineBatchComponent->AddLine(InStartPos, InEndPos, InColor);
}

void FPVDebugVisualizationBase::DrawAsPoint(UInstancedStaticMeshComponent* InstancedStaticMeshComponent, const TArray<FTransform>& InTransforms, const FLinearColor& InColor)
{
	if (InTransforms.Num() == 0)
	{
		return;
	}
	
	check(InstancedStaticMeshComponent != nullptr);
	InstancedStaticMeshComponent->AddInstances(InTransforms, false);
}

UPVLineBatchComponent* FPVDebugVisualizationBase::GetOrCreateLineComponent(FPCGSceneSetupParams& InOutParams)
{
	UPVLineBatchComponent* LineComponent = nullptr;
	InOutParams.ManagedResources.FindItemByClass<UPVLineBatchComponent>(&LineComponent);

	if (!LineComponent)
	{
		LineComponent = NewObject<UPVLineBatchComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		LineComponent->InitBounds();

		AddToScene(InOutParams, LineComponent);
	}

	return LineComponent;
}

UInstancedStaticMeshComponent* FPVDebugVisualizationBase::GetOrCreatePointComponent(FPCGSceneSetupParams& InOutParams)
{
	UInstancedStaticMeshComponent* InstancedStaticMeshComponent = nullptr;
	InOutParams.ManagedResources.FindItemByClass<UInstancedStaticMeshComponent>(&InstancedStaticMeshComponent);

	if (!InstancedStaticMeshComponent)
	{
		UStaticMesh* PointSphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/EditorMeshes/EditorSphere"));
		
		InstancedStaticMeshComponent = NewObject<UInstancedStaticMeshComponent>(GetTransientPackage(), NAME_None);
		InstancedStaticMeshComponent->SetStaticMesh(PointSphere);
		InstancedStaticMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);

		AddToScene(InOutParams, InstancedStaticMeshComponent);
	}

	return InstancedStaticMeshComponent;
}

void FPVDebugVisualizationBase::AddToScene(FPCGSceneSetupParams& InOutParams, UPrimitiveComponent* InComponent)
{
	InOutParams.ManagedResources.Add(InComponent);
	InOutParams.Scene->AddComponent(InComponent, FTransform::Identity);
}

#undef LOCTEXT_NAMESPACE