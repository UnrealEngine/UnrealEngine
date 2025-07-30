// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataVisualizations/PCGPolygon2DDataVisualization.h"

#include "Data/PCGPolygon2DData.h"
#include "Data/PCGPolygon2DInteriorData.h"

#include "AdvancedPreviewScene.h"
#include "EditorViewportClient.h"
#include "Components/SplineComponent.h"

FPCGSetupSceneFunc FPCGPolygon2DDataVisualization::GetViewportSetupFunc(const UPCGData* Data) const
{
	return[this, Data](FPCGSceneSetupParams& InOutParams)
	{
		check(InOutParams.Scene);
		check(InOutParams.EditorViewportClient);

		const UPCGPolygon2DData* PolygonData = Cast<UPCGPolygon2DData>(Data);

		if (!PolygonData)
		{
			if (const UPCGPolygon2DInteriorSurfaceData* PolygonSurfaceData = Cast<UPCGPolygon2DInteriorSurfaceData>(Data))
			{
				PolygonData = PolygonSurfaceData->GetPolygonData();
			}
		}

		if (!PolygonData)
		{
			return;
		}

		const FTransform& Transform = PolygonData->GetTransform();

		auto CreateSplineComponent = [PolygonData, &InOutParams, &Transform](const UE::Geometry::FPolygon2d& Polygon)
		{
			TObjectPtr<USplineComponent> SplineComponent = NewObject<USplineComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			
			// Setup spline - done similarly to the Create Spline node.
			{
				// Create points
				TArray<FSplinePoint> SplinePoints;
				const TArray<FVector2d>& PolygonVertices = Polygon.GetVertices();

				SplinePoints.Reserve(PolygonVertices.Num());

				for(int VertexIndex = 0; VertexIndex < PolygonVertices.Num(); ++VertexIndex)
				{
					SplinePoints.Emplace(static_cast<float>(VertexIndex),
						FVector(PolygonVertices[VertexIndex], 0.0),
						ESplinePointType::Linear);
				}

				// Set points to component
				SplineComponent->SetWorldTransform(Transform);
				SplineComponent->DefaultUpVector = Transform.GetRotation().GetUpVector();
				SplineComponent->ClearSplinePoints(/*bUpdateSpline=*/false);
				SplineComponent->AddPoints(SplinePoints, /*bUpdateSpline=*/false);
				SplineComponent->SetClosedLoop(true);
				SplineComponent->UpdateSpline();
				SplineComponent->UpdateBounds();
			}

			if (GEditor->PreviewPlatform.GetEffectivePreviewFeatureLevel() <= ERHIFeatureLevel::ES3_1)
			{
				SplineComponent->SetMobility(EComponentMobility::Static);
			}

			InOutParams.ManagedResources.Add(SplineComponent);
			InOutParams.Scene->AddComponent(SplineComponent, Transform);

			return SplineComponent;
		};

		TObjectPtr<USplineComponent> OuterPolygon = CreateSplineComponent(PolygonData->GetPolygon().GetOuter());

		for (const UE::Geometry::FPolygon2d& Hole : PolygonData->GetPolygon().GetHoles())
		{
			CreateSplineComponent(Hole);
		}

		InOutParams.FocusBounds = OuterPolygon->CalcBounds(Transform);
	};
}