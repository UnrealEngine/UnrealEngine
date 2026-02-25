// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataflowRendering/DataflowDebugMeshRenderableType.h"

#include "Components/DynamicMeshComponent.h"
#include "Dataflow/DataflowDebugDrawComponent.h"
#include "DataflowRendering/DataflowRenderableComponents.h"
#include "Debug/DebugDrawComponent.h"
#include "UObject/ObjectPtr.h"

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

UDataflowDebugMeshRenderSettings::UDataflowDebugMeshRenderSettings(const FObjectInitializer& ObjectInitializer)
{
	VertexSettings.IDsColor = FColor::Cyan;
	VertexSettings.NormalsColor = FColor::Blue;

	FaceSettings.IDsColor = FColor::Orange;
	FaceSettings.NormalsColor = FColor::Red;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class FDataflowDebugMeshSceneProxy final : public FDebugRenderSceneProxy
{
public:

	FDataflowDebugMeshSceneProxy(const UPrimitiveComponent* InComponent)
		: FDebugRenderSceneProxy(InComponent)
	{
	}
private:
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = IsShown(View);
		Result.bDynamicRelevance = true;
		// ideally the TranslucencyRelevance should be filled out by the material, here we do it conservative
		Result.bSeparateTranslucency = Result.bNormalTranslucency = true;
		return Result;
	}
};

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FDebugRenderSceneProxy* UDataflowDebugMeshComponent::CreateDebugSceneProxy()
{
	FDataflowDebugMeshSceneProxy* NewProxy = new FDataflowDebugMeshSceneProxy(this);
	if (NewProxy)
	{
		NewProxy->Texts = IDs;
		NewProxy->Lines = Normals;

		GetDebugDrawDelegateHelper().InitDelegateHelper(NewProxy);
	}
	GetDebugDrawDelegateHelper().ProcessDeferredRegister();
	return NewProxy;
}

FBoxSphereBounds UDataflowDebugMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	FBoxSphereBounds::Builder BoundsBuilder;
	BoundsBuilder += LocalToWorld.GetLocation();

	for (const UDataflowDebugMeshComponent::FLine& Line : Normals)
	{
		BoundsBuilder += LocalToWorld.TransformPosition(Line.Start);
		BoundsBuilder += LocalToWorld.TransformPosition(Line.End);
	}
	for (const UDataflowDebugMeshComponent::FText3d& Text : IDs)
	{
		BoundsBuilder += FSphere(LocalToWorld.TransformPosition(Text.Location), 10.0f); // Approximation
	}

	FBoxSphereBounds ReturnBounds(BoundsBuilder);
	ReturnBounds = ReturnBounds.ExpandBy(5);
	return ReturnBounds;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Dataflow::Private
{
	static void UpdateDebugDrawComponentFromDynamicMesh(UDataflowDebugMeshComponent& DebugDrawComponent,  UE::Geometry::FDynamicMesh3& Mesh, const UDataflowDebugMeshRenderSettings& Settings)
	{
		if (Settings.VertexSettings.bShowIDs)
		{
			DebugDrawComponent.IDs.Reserve(DebugDrawComponent.IDs.Num() + Mesh.VertexCount());
			for (const int32 VertexId : Mesh.VertexIndicesItr())
			{
				if (Mesh.IsVertex(VertexId))
				{
					UDataflowDebugMeshComponent::FText3d Text;
					Text.Color = Settings.VertexSettings.IDsColor;
					Text.Location = Mesh.GetVertex(VertexId);
					Text.Text = FString::FromInt(VertexId);
					DebugDrawComponent.IDs.Add(MoveTemp(Text));
				}
			}			
		}
		if (Settings.VertexSettings.bShowNormals)
		{
			DebugDrawComponent.Normals.Reserve(DebugDrawComponent.Normals.Num() + Mesh.VertexCount());
			if (Mesh.HasVertexNormals())
			{
				for (const int32 VertexId : Mesh.VertexIndicesItr())
				{
					if (Mesh.IsVertex(VertexId))
					{
						const FVector Position = Mesh.GetVertex(VertexId);
						UDataflowDebugMeshComponent::FLine Line(
							/* Start */ Position,
							/* End   */ Position + FVector(Mesh.GetVertexNormal(VertexId) * Settings.VertexSettings.NormalsLength),
							/* Color */ Settings.VertexSettings.NormalsColor,
							/* Thickness */ Settings.VertexSettings.NormalsThickness
						);
						DebugDrawComponent.Normals.Add(MoveTemp(Line));
					}
				}
			}
			else if (Mesh.HasAttributes() && Mesh.Attributes()->PrimaryNormals())
			{
				const UE::Geometry::FDynamicMeshNormalOverlay* const NormalOverlay = Mesh.Attributes()->PrimaryNormals();

				TArray<int> OverlayElements;
				for (const int32 VertexId : Mesh.VertexIndicesItr())
				{
					if (Mesh.IsVertex(VertexId))
					{
						OverlayElements.Reset();
						NormalOverlay->GetVertexElements(VertexId, OverlayElements);

						FVector3f AvgNormal(0.0f, 0.0f, 0.0f);
						if (OverlayElements.Num() > 0)
						{
							for (int32 ElementID : OverlayElements)
							{
								AvgNormal += NormalOverlay->GetElement(ElementID);
							}
							AvgNormal /= (float)OverlayElements.Num();
						}

						const FVector Position = Mesh.GetVertex(VertexId);
						UDataflowDebugMeshComponent::FLine Line(
							/* Start */ Position,
							/* End   */ Position + FVector(AvgNormal * Settings.VertexSettings.NormalsLength),
							/* Color */ Settings.VertexSettings.NormalsColor,
							/* Thickness */ Settings.VertexSettings.NormalsThickness
						);
						DebugDrawComponent.Normals.Add(MoveTemp(Line));
					}
				}
			}
		}
		if (Settings.FaceSettings.bShowIDs)
		{
			DebugDrawComponent.IDs.Reserve(DebugDrawComponent.IDs.Num() + Mesh.VertexCount());
			for (const int32 TriangleId : Mesh.TriangleIndicesItr())
			{
				if (Mesh.IsTriangle(TriangleId))
				{
					const UE::Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleId);
					const FVector Vtx0 = Mesh.GetVertex(Triangle[0]);
					const FVector Vtx1 = Mesh.GetVertex(Triangle[1]);
					const FVector Vtx2 = Mesh.GetVertex(Triangle[2]);
					const FVector Center = (Vtx0 + Vtx1 + Vtx2) / 3.0;

					UDataflowDebugMeshComponent::FText3d Text;
					Text.Color = Settings.FaceSettings.IDsColor;
					Text.Location = Center;
					Text.Text = FString::FromInt(TriangleId);
					DebugDrawComponent.IDs.Add(MoveTemp(Text));
				}
			}
		}
		if (Settings.FaceSettings.bShowNormals)
		{
			DebugDrawComponent.Normals.Reserve(DebugDrawComponent.Normals.Num() + Mesh.VertexCount());
			for (const int32 TriangleId : Mesh.TriangleIndicesItr())
			{
				if (Mesh.IsTriangle(TriangleId))
				{
					const UE::Geometry::FIndex3i Triangle = Mesh.GetTriangle(TriangleId);
					const FVector Vtx0 = Mesh.GetVertex(Triangle[0]);
					const FVector Vtx1 = Mesh.GetVertex(Triangle[1]);
					const FVector Vtx2 = Mesh.GetVertex(Triangle[2]);
					const FVector Center = (Vtx0 + Vtx1 + Vtx2) / 3.0;

					UDataflowDebugMeshComponent::FLine Line(
						/* Start */ Center,
						/* End   */ Center + FVector(Mesh.GetTriNormal(TriangleId) * Settings.FaceSettings.NormalsLength),
						/* Color */ Settings.FaceSettings.NormalsColor,
						/* Thickness */ Settings.FaceSettings.NormalsThickness
					);
					DebugDrawComponent.Normals.Add(MoveTemp(Line));
				}
			}
		}
	}

	void AddDebugComponents(FRenderableComponents& OutComponents, const UDataflowDebugMeshRenderSettings& Settings)
	{
		static FName DebugMeshComponentBaseName = TEXT("DebugInfo");

		const TArray<UPrimitiveComponent*> InputComponents = OutComponents.GetComponents();
		for (UPrimitiveComponent* InComponent : InputComponents)
		{
			if (UDynamicMeshComponent* DynamicMeshComponent = Cast<UDynamicMeshComponent>(InComponent))
			{
				if (UE::Geometry::FDynamicMesh3* Mesh = DynamicMeshComponent->GetMesh())
				{
					if (UDataflowDebugMeshComponent* DebugDrawComponent = OutComponents.AddNewComponent<UDataflowDebugMeshComponent>(DebugMeshComponentBaseName, DynamicMeshComponent))
					{
						UpdateDebugDrawComponentFromDynamicMesh(*DebugDrawComponent, *Mesh, Settings);
					}
				}
			}
			// TODO : extend this for Static mesh potentially 
		}
	}
}