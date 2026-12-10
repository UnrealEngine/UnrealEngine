// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/StaticMeshComponent.h"
#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "MeshDescription.h"
#include "MeshPaintCore.h"
#include "MeshPaintUVAtlas.h"
#include "Misc/AutomationTest.h"
#include "Rendering/ColorVertexBuffer.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshComponentLODInfo.h"
#include "StaticMeshResources.h"
#include "Templates/Function.h"
#include "Tests/MeshPaintGpuTestUtils.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

// Vertex color strokes through the paint core. A stroke is a layer over the colors the vertices had when it began: the
// brush strength is the opacity of the whole stroke, flow below 1 builds up toward it, and the channel mask says which
// channels the layer shows on. The tests live here for the scene helpers of this module.

namespace UE::MeshPaintingGpu::Tests
{
	/** Vertices along each side of the floor of the vertex stroke mesh, 12.5 units apart, from 0 to 100. */
	inline constexpr int32 GVertexStrokeGridSize = 9;

	/** A floor of quads in z = 0 that faces +Z, with InGridSize vertices a side over 100 x 100 units. Vertex x + y * InGridSize is at (x, y) of the grid. */
	static void MakeVertexStrokeFloor(const int32 InGridSize, FTestGeometryStorage& OutStorage)
	{
		const float Step = 100.0f / (float)(InGridSize - 1);
		for (int32 Y = 0; Y < InGridSize; ++Y)
		{
			for (int32 X = 0; X < InGridSize; ++X)
			{
				OutStorage.Positions.Add(FVector3f((float)X * Step, (float)Y * Step, 0.0f));
				OutStorage.UVs.Add(FVector2f((float)X, (float)Y) / (float)(InGridSize - 1));
			}
		}
		for (int32 Y = 0; Y + 1 < InGridSize; ++Y)
		{
			for (int32 X = 0; X + 1 < InGridSize; ++X)
			{
				const uint32 Corner = (uint32)(Y * InGridSize + X);
				// The paint adapters call a triangle front facing from the side of (V2 - V0) x (V1 - V0).
				const uint32 Quad[6] = { Corner, Corner + (uint32)InGridSize + 1, Corner + 1, Corner, Corner + (uint32)InGridSize, Corner + (uint32)InGridSize + 1 };
				OutStorage.Indices.Append(Quad, 6);
			}
		}
	}

	static void FillVertexStrokeMeshDescription(FTestGeometryStorage const& InStorage, const FName InSlotName, FMeshDescription& OutMeshDescription)
	{
		FStaticMeshAttributes Attributes(OutMeshDescription);
		Attributes.Register();
		TVertexAttributesRef<FVector3f> VertexPositions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesRef<FVector3f> VertexInstanceNormals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesRef<FVector3f> VertexInstanceTangents = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesRef<float> VertexInstanceBinormalSigns = Attributes.GetVertexInstanceBinormalSigns();
		TVertexInstanceAttributesRef<FVector2f> VertexInstanceUVs = Attributes.GetVertexInstanceUVs();
		VertexInstanceUVs.SetNumChannels(1);
		const FPolygonGroupID PolygonGroup = OutMeshDescription.CreatePolygonGroup();
		Attributes.GetPolygonGroupMaterialSlotNames()[PolygonGroup] = InSlotName;

		// One vertex instance per vertex, so the render vertices keep the order of the storage.
		TArray<FVertexInstanceID> VertexInstances;
		for (int32 VertexIndex = 0; VertexIndex < InStorage.Positions.Num(); ++VertexIndex)
		{
			const FVertexID Vertex = OutMeshDescription.CreateVertex();
			VertexPositions[Vertex] = InStorage.Positions[VertexIndex];
			const FVertexInstanceID VertexInstance = OutMeshDescription.CreateVertexInstance(Vertex);
			VertexInstanceNormals[VertexInstance] = FVector3f::UpVector;
			VertexInstanceTangents[VertexInstance] = FVector3f::ForwardVector;
			VertexInstanceBinormalSigns[VertexInstance] = 1.0f;
			VertexInstanceUVs.Set(VertexInstance, 0, InStorage.UVs[VertexIndex]);
			VertexInstances.Add(VertexInstance);
		}
		for (int32 Index = 0; Index + 2 < InStorage.Indices.Num(); Index += 3)
		{
			const FVertexInstanceID Corners[3] = { VertexInstances[InStorage.Indices[Index]], VertexInstances[InStorage.Indices[Index + 1]], VertexInstances[InStorage.Indices[Index + 2]] };
			OutMeshDescription.CreateTriangle(PolygonGroup, Corners);
		}
	}

	/** The floor with InGridSize vertices a side as LOD 0, and with 5 a side as LOD 1. */
	static UStaticMesh* MakeVertexStrokeMesh(const int32 InGridSize = GVertexStrokeGridSize)
	{
		const FName SlotName(TEXT("Default"));
		FTestGeometryStorage Storages[2];
		MakeVertexStrokeFloor(InGridSize, Storages[0]);
		MakeVertexStrokeFloor(5, Storages[1]);
		FMeshDescription MeshDescriptions[2];
		FillVertexStrokeMeshDescription(Storages[0], SlotName, MeshDescriptions[0]);
		FillVertexStrokeMeshDescription(Storages[1], SlotName, MeshDescriptions[1]);

		UStaticMesh* Mesh = NewObject<UStaticMesh>(GetTransientPackage(), NAME_None, RF_Transient);
		Mesh->GetStaticMaterials().Add(FStaticMaterial(nullptr, SlotName, SlotName));
		UStaticMesh::FBuildMeshDescriptionsParams Params;
		Params.bMarkPackageDirty = false;
		Params.bAllowCpuAccess = true;
		Params.bCommitMeshDescription = false;
		// The fast build keeps the vertices as they are and the paint adapter reads them on the CPU.
		Params.bFastBuild = true;
		if (!Mesh->BuildFromMeshDescriptions({ &MeshDescriptions[0], &MeshDescriptions[1] }, Params))
		{
			return nullptr;
		}
		return Mesh;
	}

	/** The color a vertex of a component draws with at a LOD: its instance color, or white when the LOD has none, as the mesh has no colors. */
	static FColor GetVertexStrokeColor(UStaticMeshComponent const* InComponent, const int32 InLODIndex, const int32 InVertexIndex)
	{
		if (InComponent->LODData.IsValidIndex(InLODIndex))
		{
			FColorVertexBuffer const* Colors = InComponent->LODData[InLODIndex].OverrideVertexColors;
			if (Colors != nullptr && InVertexIndex < (int32)Colors->GetNumVertices())
			{
				return Colors->VertexColor((uint32)InVertexIndex);
			}
		}
		return FColor::White;
	}

	static bool IsNearVertexStrokeColor(FColor const& InColor, const int32 InR, const int32 InG, const int32 InB, const int32 InA)
	{
		return FMath::Abs((int32)InColor.R - InR) <= 1 && FMath::Abs((int32)InColor.G - InG) <= 1 && FMath::Abs((int32)InColor.B - InB) <= 1 && FMath::Abs((int32)InColor.A - InA) <= 1;
	}

	/** A hard red brush of radius 20 at half opacity that writes red, green and blue. */
	static FMeshPaintBrush MakeVertexStrokeBrush()
	{
		FMeshPaintBrush Brush;
		Brush.Radius = 20.0f;
		Brush.Strength = 0.5f;
		Brush.Falloff = 0.0f;
		Brush.PaintColor = FLinearColor(1.0f, 0.0f, 0.0f, 1.0f);
		Brush.EraseColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);
		return Brush;
	}

	static FMeshPaintDab MakeVertexStrokeDab(FVector const& InLocation, FVector const& InNormal = FVector::UpVector, const bool bInErase = false)
	{
		FMeshPaintDab Dab;
		Dab.Location = InLocation;
		Dab.Normal = InNormal;
		Dab.bErase = bInErase;
		return Dab;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintVertexStrokeTest, "Editor.MeshPainting.Gpu.VertexStroke", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintVertexStrokeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingGpu;

	UStaticMesh* Mesh = Tests::MakeVertexStrokeMesh();
	if (!TestNotNull(TEXT("The vertex stroke mesh was built"), Mesh))
	{
		return false;
	}

	// The vertex in the middle of the floor, and one too far from it for the brush.
	constexpr int32 GridSize = Tests::GVertexStrokeGridSize;
	constexpr int32 CentreVertex = 4 + 4 * GridSize;
	constexpr int32 FarVertex = 0;
	const FVector Centre(50.0, 50.0, 0.0);

	// Each case paints a new component, so the colors start white.
	const auto RunCase = [this, Mesh](TCHAR const* InName, TFunctionRef<void(UStaticMeshComponent*)> InCase)
	{
		Tests::FTestPaintScene Scene(Mesh, TConstArrayView<UMaterialInterface*>());
		if (!TestNotNull(*FString::Printf(TEXT("%s: the scene was set up"), InName), Scene.Component))
		{
			return;
		}
		InCase(Scene.Component);
	};
	const auto Paint = [](UStaticMeshComponent* InComponent, FMeshPaintBrush const& InBrush, TConstArrayView<FMeshPaintDab> InDabs) -> int32
	{
		UMeshComponent* Components[] = { InComponent };
		FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::VertexColor, InBrush, INVTEXT("Mesh paint test stroke"));
		Stroke.ApplyDabs(InDabs);
		Stroke.End();
		return Stroke.GetPaintedComponents().Num();
	};

	// The strength is the opacity of the stroke: five dabs on a vertex leave what one leaves.
	RunCase(TEXT("Opacity"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		const FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		TArray<FMeshPaintDab> Dabs;
		Dabs.Init(Tests::MakeVertexStrokeDab(Centre), 5);
		TestEqual(TEXT("Opacity: the component counts as painted"), Paint(InComponent, Brush, Dabs), 1);
		TestTrue(TEXT("Opacity: five dabs at half opacity leave the vertex half way to the paint color"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 255, 128, 128, 255));
		TestTrue(TEXT("Opacity: a vertex out of reach keeps its color"), Tests::GetVertexStrokeColor(InComponent, 0, FarVertex) == FColor::White);

		// The next stroke is a new layer, over the result of the first.
		Paint(InComponent, Brush, MakeArrayView(Dabs.GetData(), 1));
		TestTrue(TEXT("Opacity: a second stroke paints over the result of the first"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 255, 64, 64, 255));
	});

	// Flow below 1: each dab takes the vertex a share of the way to the opacity.
	RunCase(TEXT("Flow"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		Brush.Flow = 0.5f;
		TArray<FMeshPaintDab> Dabs;
		Dabs.Init(Tests::MakeVertexStrokeDab(Centre), 2);
		Paint(InComponent, Brush, MakeArrayView(Dabs.GetData(), 1));
		TestTrue(TEXT("Flow: one dab at flow 0.5 shows a quarter of the paint color"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 255, 191, 191, 255));
	});
	RunCase(TEXT("Flow"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		Brush.Flow = 0.5f;
		TArray<FMeshPaintDab> Dabs;
		Dabs.Init(Tests::MakeVertexStrokeDab(Centre), 2);
		Paint(InComponent, Brush, Dabs);
		TestTrue(TEXT("Flow: two dabs at flow 0.5 show three eighths of the paint color"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 255, 159, 159, 255));

		Brush.Flow = 0.0f;
		Brush.PaintColor = FLinearColor::Black;
		const FColor Before = Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex);
		TestEqual(TEXT("Flow: a stroke at flow 0 paints no component"), Paint(InComponent, Brush, Dabs), 0);
		TestTrue(TEXT("Flow: a stroke at flow 0 changes no vertex"), Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex) == Before);
	});

	// The channel mask, and the erase color.
	RunCase(TEXT("Channels"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		Brush.Strength = 1.0f;
		Brush.bWriteGreen = false;
		const FMeshPaintDab Dab = Tests::MakeVertexStrokeDab(Centre);
		Paint(InComponent, Brush, MakeArrayView(&Dab, 1));
		TestTrue(TEXT("Channels: a channel the brush doesn't write keeps its value"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 255, 255, 0, 255));

		Brush.bWriteGreen = true;
		Brush.bWriteAlpha = true;
		Brush.EraseColor = FLinearColor(0.0f, 0.0f, 1.0f, 0.0f);
		const FMeshPaintDab EraseDab = Tests::MakeVertexStrokeDab(Centre, FVector::UpVector, true);
		Paint(InComponent, Brush, MakeArrayView(&EraseDab, 1));
		TestTrue(TEXT("Channels: an erasing dab paints the erase color, alpha included when the brush writes it"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 0, 0, 255, 0));
	});

	// The culling angle: the floor faces +Z, a dab that faces +X is a quarter turn from it.
	RunCase(TEXT("Culling angle"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		Brush.Strength = 1.0f;
		const FMeshPaintDab SideDab = Tests::MakeVertexStrokeDab(Centre, FVector::ForwardVector);
		TestEqual(TEXT("Culling angle: at 90 degrees a surface a quarter turn away takes no paint"), Paint(InComponent, Brush, MakeArrayView(&SideDab, 1)), 0);
		TestTrue(TEXT("Culling angle: the vertex keeps its color"), Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex) == FColor::White);

		Brush.BackfaceAngle = 120.0f;
		TestEqual(TEXT("Culling angle: at 120 degrees it takes paint"), Paint(InComponent, Brush, MakeArrayView(&SideDab, 1)), 1);
		TestTrue(TEXT("Culling angle: the vertex is painted"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 255, 0, 0, 255));
	});
	RunCase(TEXT("Culling angle"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		Brush.Strength = 1.0f;
		Brush.bOnlyFrontFacing = false;
		const FMeshPaintDab BackDab = Tests::MakeVertexStrokeDab(Centre, -FVector::UpVector);
		TestEqual(TEXT("Culling angle: without front facing only, the back of the floor takes paint"), Paint(InComponent, Brush, MakeArrayView(&BackDab, 1)), 1);
	});

	// Fill: every vertex, at the opacity, on the channels the brush writes.
	RunCase(TEXT("Fill"), [this](UStaticMeshComponent* InComponent)
	{
		FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		Brush.bWriteBlue = false;
		// The flow is not for a fill.
		Brush.Flow = 0.25f;
		UMeshComponent* Components[] = { InComponent };
		FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::VertexColor, Brush, INVTEXT("Mesh paint test fill"));
		TestTrue(TEXT("Fill: the vertex color backend fills"), Stroke.Fill());
		Stroke.End();
		int32 NumUnlike = 0;
		for (int32 VertexIndex = 0; VertexIndex < GridSize * GridSize; ++VertexIndex)
		{
			NumUnlike += Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, VertexIndex), 255, 128, 255, 255) ? 0 : 1;
		}
		TestEqual(TEXT("Fill: every vertex is half way to the paint color on the channels the brush writes"), NumUnlike, 0);
		TestEqual(TEXT("Fill: the component counts as painted"), Stroke.GetPaintedComponents().Num(), 1);
	});

	// Cancel puts the colors back.
	RunCase(TEXT("Cancel"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		const FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		const FMeshPaintDab Dab = Tests::MakeVertexStrokeDab(Centre);
		Paint(InComponent, Brush, MakeArrayView(&Dab, 1));
		const FColor Painted = Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex);
		{
			UMeshComponent* Components[] = { InComponent };
			FMeshPaintBrush OtherBrush = Brush;
			OtherBrush.PaintColor = FLinearColor::Black;
			OtherBrush.Strength = 1.0f;
			FMeshPaintStroke Stroke(Components, EMeshPaintStrokeTarget::VertexColor, OtherBrush, INVTEXT("Mesh paint test stroke"));
			Stroke.ApplyDab(Dab);
			TestTrue(TEXT("Cancel: the stroke shows while it runs"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 0, 0, 0, 255));
			Stroke.Cancel();
		}
		TestTrue(TEXT("Cancel: the vertex is back to what the stroke before left"), Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex) == Painted);
	});

	// A stroke on LOD 1 paints the colors of LOD 1 and leaves LOD 0 alone.
	RunCase(TEXT("LOD 1"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		Brush.Strength = 1.0f;
		Brush.LODIndex = 1;
		const FMeshPaintDab Dab = Tests::MakeVertexStrokeDab(Centre);
		TestEqual(TEXT("LOD 1: the component counts as painted"), Paint(InComponent, Brush, MakeArrayView(&Dab, 1)), 1);
		// The middle of the 5 x 5 floor of LOD 1.
		TestTrue(TEXT("LOD 1: the vertex of LOD 1 under the dab is painted"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 1, 2 + 2 * 5), 255, 0, 0, 255));
		TestTrue(TEXT("LOD 1: the vertex of LOD 0 under the dab keeps its color"), Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex) == FColor::White);
	});

	// A stroke on LOD 0 that propagates brings its colors to LOD 1, and one that doesn't leaves LOD 1 alone.
	RunCase(TEXT("Propagation"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		Brush.Strength = 1.0f;
		Brush.Radius = 30.0f;
		Brush.bPropagateToLODs = false;
		const FMeshPaintDab Dab = Tests::MakeVertexStrokeDab(Centre);
		Paint(InComponent, Brush, MakeArrayView(&Dab, 1));
		TestTrue(TEXT("Propagation: LOD 0 is painted"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 255, 0, 0, 255));
		TestTrue(TEXT("Propagation: without it LOD 1 keeps its color"), Tests::GetVertexStrokeColor(InComponent, 1, 2 + 2 * 5) == FColor::White);

		Brush.bPropagateToLODs = true;
		Paint(InComponent, Brush, MakeArrayView(&Dab, 1));
		TestTrue(TEXT("Propagation: with it the vertex of LOD 1 under the dab takes the color of LOD 0"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 1, 2 + 2 * 5), 255, 0, 0, 255));
	});

	// Texture blend weights for three textures are the red, green and blue channels. The weights tool paints the color of
	// one texture having all the weight, so a stroke moves every weight toward that and their sum stays what it was.
	RunCase(TEXT("Weights"), [this, &Paint, &Centre](UStaticMeshComponent* InComponent)
	{
		FMeshPaintBrush Brush = Tests::MakeVertexStrokeBrush();
		Brush.bWriteAlpha = false;
		const FMeshPaintDab Dab = Tests::MakeVertexStrokeDab(Centre);

		// An unpainted vertex is white, which is more weight than 1. A stroke at full opacity leaves the first texture alone.
		Brush.Strength = 1.0f;
		Brush.PaintColor = FLinearColor(1.0f, 0.0f, 0.0f, 0.0f);
		Paint(InComponent, Brush, MakeArrayView(&Dab, 1));
		TestTrue(TEXT("Weights: a stroke at full opacity gives one texture all the weight"), Tests::IsNearVertexStrokeColor(Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex), 255, 0, 0, 255));

		Brush.Strength = 0.25f;
		Brush.PaintColor = FLinearColor(0.0f, 1.0f, 0.0f, 0.0f);
		Paint(InComponent, Brush, MakeArrayView(&Dab, 1));
		const FColor Color = Tests::GetVertexStrokeColor(InComponent, 0, CentreVertex);
		TestTrue(TEXT("Weights: a stroke at a quarter opacity moves a quarter of the weight to the painted texture"), Tests::IsNearVertexStrokeColor(Color, 191, 64, 0, 255));
		TestTrue(TEXT("Weights: the weights still add up to 1"), FMath::Abs((int32)Color.R + (int32)Color.G + (int32)Color.B - 255) <= 1);
	});
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
