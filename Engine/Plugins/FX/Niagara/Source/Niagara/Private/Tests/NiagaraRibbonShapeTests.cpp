// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "NiagaraRendererRibbons.h"
#include "NiagaraRibbonRendererProperties.h"

namespace NiagaraRibbonShapeTestLocal
{
	/**
	 * Exposes the protected static shape generators. The type exists only to name them; it is never
	 * instantiated.
	 */
	struct FRibbonShapeGenerators : public FNiagaraRendererRibbons
	{
		using FNiagaraRendererRibbons::GenerateShapeStatePlane;
		using FNiagaraRendererRibbons::GenerateShapeStateMultiPlane;
		using FNiagaraRendererRibbons::GenerateShapeStateTube;
		using FNiagaraRendererRibbons::GenerateShapeStateCustom;
	};

	static constexpr float Tolerance = 1.e-4f;

	static FNiagaraRibbonShapePoint MakePoint(const FVector2f& Position, const FVector2f& Normal = FVector2f::ZeroVector, float TextureV = 0.0f)
	{
		FNiagaraRibbonShapePoint Point;
		Point.Position = Position;
		Point.Normal = Normal;
		Point.TextureV = TextureV;
		return Point;
	}

	static FString ToString(const FVector2f& Value)
	{
		return FString::Printf(TEXT("(%.4f, %.4f)"), Value.X, Value.Y);
	}
}

BEGIN_DEFINE_SPEC(FNiagaraRibbonShapeSpec, "Niagara.Runtime.Renderers.RibbonShape", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	void TestVector(const FString& What, const FVector2f& Actual, const FVector2f& Expected)
	{
		TestTrue(FString::Printf(TEXT("%s: expected %s, got %s"), *What, *NiagaraRibbonShapeTestLocal::ToString(Expected), *NiagaraRibbonShapeTestLocal::ToString(Actual)), Actual.Equals(Expected, NiagaraRibbonShapeTestLocal::Tolerance));
	}

	/**
	 * Invariants every shape shares: the slice has NumVerticesInSlice vertices, each pair of slice
	 * indices is one edge that becomes two triangles per segment, every index addresses a slice vertex,
	 * and the vertex id bits can address every slice vertex.
	 */
	void TestCommonInvariants(const FString& What, const FNiagaraRibbonShapeGeometryData& State, int32 ExpectedVertices, int32 ExpectedEdges)
	{
		TestEqual(What + TEXT(": NumVerticesInSlice"), State.NumVerticesInSlice, ExpectedVertices);
		TestEqual(What + TEXT(": slice vertex data count"), State.SliceVertexData.Num(), ExpectedVertices);
		TestEqual(What + TEXT(": slice index count is two per edge"), State.SliceTriangleToVertexIds.Num(), 2 * ExpectedEdges);
		TestEqual(What + TEXT(": TrianglesPerSegment is two per edge"), State.TrianglesPerSegment, 2 * ExpectedEdges);
		for (int32 i = 0; i < State.SliceTriangleToVertexIds.Num(); ++i)
		{
			if (!TestTrue(FString::Printf(TEXT("%s: slice index %d addresses a slice vertex"), *What, i), State.SliceTriangleToVertexIds[i] < uint32(ExpectedVertices)))
			{
				break;
			}
		}
		TestTrue(What + TEXT(": vertex id bits address every slice vertex"), (int64(1) << State.BitsNeededForShape) >= int64(ExpectedVertices));
		TestEqual(What + TEXT(": vertex id mask covers exactly the vertex id bits"), uint32(State.BitMaskForShape), uint32((uint64(1) << State.BitsNeededForShape) - 1));
	}
END_DEFINE_SPEC(FNiagaraRibbonShapeSpec)

void FNiagaraRibbonShapeSpec::Define()
{
	using namespace NiagaraRibbonShapeTestLocal;

	Describe("Plane", [this]()
	{
		It("spans the unit width along X with segments evenly spaced, facing +Y", [this]()
		{
			constexpr int32 Segments = 4;
			FNiagaraRibbonShapeGeometryData State;
			FRibbonShapeGenerators::GenerateShapeStatePlane(State, Segments, true);

			TestEqual(TEXT("Shape mode"), State.Shape, ENiagaraRibbonShapeMode::Plane);
			TestFalse(TEXT("Material backface culling keeps backface culling enabled"), State.bDisableBackfaceCulling);
			TestCommonInvariants(TEXT("Plane"), State, Segments + 1, Segments);
			if (State.SliceVertexData.Num() == Segments + 1)
			{
				const float Xs[Segments + 1] = { -0.5f, -0.25f, 0.0f, 0.25f, 0.5f };
				const float Vs[Segments + 1] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };
				for (int32 i = 0; i <= Segments; ++i)
				{
					TestVector(FString::Printf(TEXT("Plane vertex %d position"), i), State.SliceVertexData[i].Position, FVector2f(Xs[i], 0.0f));
					TestVector(FString::Printf(TEXT("Plane vertex %d normal"), i), State.SliceVertexData[i].Normal, FVector2f(0.0f, 1.0f));
					TestEqual(FString::Printf(TEXT("Plane vertex %d texture V"), i), State.SliceVertexData[i].TextureV, Vs[i], Tolerance);
				}
			}
			TestEqual(TEXT("Plane edges join neighbouring vertices"), FString::JoinBy(State.SliceTriangleToVertexIds, TEXT(","), [](uint32 Id) { return FString::FromInt(Id); }), FString(TEXT("0,1,1,2,2,3,3,4")));

			FNiagaraRibbonShapeGeometryData Unculled;
			FRibbonShapeGenerators::GenerateShapeStatePlane(Unculled, 1, false);
			TestTrue(TEXT("Without material backface culling the plane is two sided"), Unculled.bDisableBackfaceCulling);
			TestCommonInvariants(TEXT("Plane with one segment"), Unculled, 2, 1);
		});
	});

	Describe("MultiPlane", [this]()
	{
		It("places each plane through the origin, rotated by an equal share of 180 degrees", [this]()
		{
			constexpr int32 Planes = 3;
			constexpr int32 Segments = 2;
			FNiagaraRibbonShapeGeometryData State;
			FRibbonShapeGenerators::GenerateShapeStateMultiPlane(State, Planes, Segments, false, false);

			TestEqual(TEXT("Shape mode"), State.Shape, ENiagaraRibbonShapeMode::MultiPlane);
			TestTrue(TEXT("Single sided planes flip their normal to the view"), State.bShouldFlipNormalToView);
			TestTrue(TEXT("Single sided planes disable backface culling"), State.bDisableBackfaceCulling);
			TestCommonInvariants(TEXT("MultiPlane"), State, Planes * (Segments + 1), Planes * Segments);
			if (State.SliceVertexData.Num() == Planes * (Segments + 1))
			{
				for (int32 Plane = 0; Plane < Planes; ++Plane)
				{
					const float Angle = FMath::DegreesToRadians(60.0f * float(Plane));
					const FVector2f Direction(FMath::Cos(Angle), FMath::Sin(Angle));
					const FVector2f Normal(-FMath::Sin(Angle), FMath::Cos(Angle));
					for (int32 Vertex = 0; Vertex <= Segments; ++Vertex)
					{
						const int32 Index = Plane * (Segments + 1) + Vertex;
						const float Along = float(Vertex) / float(Segments) - 0.5f;
						TestVector(FString::Printf(TEXT("Plane %d vertex %d position"), Plane, Vertex), State.SliceVertexData[Index].Position, Direction * Along);
						TestVector(FString::Printf(TEXT("Plane %d vertex %d normal"), Plane, Vertex), State.SliceVertexData[Index].Normal, Normal);
					}
				}
			}
			// Edges stay within one plane: no edge joins the last vertex of a plane to the first of the next.
			for (int32 Edge = 0; Edge + 1 < State.SliceTriangleToVertexIds.Num(); Edge += 2)
			{
				const uint32 A = State.SliceTriangleToVertexIds[Edge];
				const uint32 B = State.SliceTriangleToVertexIds[Edge + 1];
				TestEqual(FString::Printf(TEXT("MultiPlane edge %d stays within one plane"), Edge / 2), A / uint32(Segments + 1), B / uint32(Segments + 1));
			}
		});

		It("adds a back face with opposite normals and reversed winding for accurate geometry", [this]()
		{
			constexpr int32 Planes = 2;
			constexpr int32 Segments = 1;
			FNiagaraRibbonShapeGeometryData State;
			FRibbonShapeGenerators::GenerateShapeStateMultiPlane(State, Planes, Segments, true, false);

			constexpr int32 FrontVertices = Planes * (Segments + 1);
			TestFalse(TEXT("Accurate geometry does not flip normals to the view"), State.bShouldFlipNormalToView);
			TestFalse(TEXT("Accurate geometry keeps backface culling"), State.bDisableBackfaceCulling);
			TestCommonInvariants(TEXT("MultiPlane accurate"), State, 2 * FrontVertices, 2 * Planes * Segments);
			if (State.SliceVertexData.Num() == 2 * FrontVertices)
			{
				for (int32 i = 0; i < FrontVertices; ++i)
				{
					TestVector(FString::Printf(TEXT("Back vertex %d shares the front position"), i), State.SliceVertexData[FrontVertices + i].Position, State.SliceVertexData[i].Position);
					TestVector(FString::Printf(TEXT("Back vertex %d has the opposite normal"), i), State.SliceVertexData[FrontVertices + i].Normal, -State.SliceVertexData[i].Normal);
				}
			}
			TestEqual(TEXT("Each plane's back edge reverses its front edge"), FString::JoinBy(State.SliceTriangleToVertexIds, TEXT(","), [](uint32 Id) { return FString::FromInt(Id); }), FString(TEXT("0,1,5,4,2,3,7,6")));
		});
	});

	Describe("Tube", [this]()
	{
		It("places vertices on a circle of unit diameter with outward normals and closes the seam", [this]()
		{
			constexpr int32 Subdivisions = 6;
			FNiagaraRibbonShapeGeometryData State;
			FRibbonShapeGenerators::GenerateShapeStateTube(State, Subdivisions, false);

			TestEqual(TEXT("Shape mode"), State.Shape, ENiagaraRibbonShapeMode::Tube);
			TestCommonInvariants(TEXT("Tube"), State, Subdivisions + 1, Subdivisions);
			if (State.SliceVertexData.Num() == Subdivisions + 1)
			{
				for (int32 i = 0; i <= Subdivisions; ++i)
				{
					const FNiagaraRibbonShapeGeometryData::FVertex& Vertex = State.SliceVertexData[i];
					TestEqual(FString::Printf(TEXT("Tube vertex %d lies on the radius 0.5 circle"), i), Vertex.Position.Size(), 0.5f, Tolerance);
					TestVector(FString::Printf(TEXT("Tube vertex %d normal points outward"), i), Vertex.Normal, Vertex.Position * 2.0f);
					TestEqual(FString::Printf(TEXT("Tube vertex %d texture V goes once around"), i), Vertex.TextureV, float(i) / float(Subdivisions), Tolerance);
					if (i > 0)
					{
						const FVector2f& Previous = State.SliceVertexData[i - 1].Position;
						// Chord length for an equal step of 360 / Subdivisions degrees on a radius 0.5 circle.
						const float ExpectedChord = 2.0f * 0.5f * FMath::Sin(PI / float(Subdivisions));
						TestEqual(FString::Printf(TEXT("Tube vertices %d and %d are one equal step apart"), i - 1, i), FVector2f::Distance(Previous, Vertex.Position), ExpectedChord, Tolerance);
					}
				}
				TestVector(TEXT("Tube seam: the last vertex repeats the first position"), State.SliceVertexData[Subdivisions].Position, State.SliceVertexData[0].Position);
			}
			TestEqual(TEXT("Tube edges run around the circle to the seam vertex"), FString::JoinBy(State.SliceTriangleToVertexIds, TEXT(","), [](uint32 Id) { return FString::FromInt(Id); }), FString(TEXT("0,1,1,2,2,3,3,4,4,5,5,6")));
		});
	});

	Describe("Custom", [this]()
	{
		It("closes a closed shape by repeating the first vertex and derives missing normals and V", [this]()
		{
			const FNiagaraRibbonShapePoint Points[] =
			{
				MakePoint(FVector2f(1.0f, 0.0f)),
				MakePoint(FVector2f(0.0f, 2.0f), FVector2f(0.0f, -1.0f)),
				MakePoint(FVector2f(-3.0f, 0.0f)),
				MakePoint(FVector2f(0.0f, -4.0f)),
			};
			FNiagaraRibbonShapeGeometryData State;
			FRibbonShapeGenerators::GenerateShapeStateCustom(State, Points, true, true);

			TestEqual(TEXT("Shape mode"), State.Shape, ENiagaraRibbonShapeMode::Custom);
			TestCommonInvariants(TEXT("Custom closed"), State, 5, 4);
			if (State.SliceVertexData.Num() == 5)
			{
				for (int32 i = 0; i < 5; ++i)
				{
					const FNiagaraRibbonShapePoint& Source = Points[i % 4];
					const FNiagaraRibbonShapeGeometryData::FVertex& Vertex = State.SliceVertexData[i];
					TestVector(FString::Printf(TEXT("Custom closed vertex %d position"), i), Vertex.Position, Source.Position);
					TestEqual(FString::Printf(TEXT("Custom closed vertex %d texture V spreads 0..1 around the loop"), i), Vertex.TextureV, float(i) / 4.0f, Tolerance);
				}
				TestVector(TEXT("A zero normal defaults to the outward direction of the position"), State.SliceVertexData[2].Normal, FVector2f(-1.0f, 0.0f));
				TestVector(TEXT("An explicit normal is kept"), State.SliceVertexData[1].Normal, FVector2f(0.0f, -1.0f));
			}
			TestEqual(TEXT("Closed custom edges include the edge back to the start"), FString::JoinBy(State.SliceTriangleToVertexIds, TEXT(","), [](uint32 Id) { return FString::FromInt(Id); }), FString(TEXT("0,1,1,2,2,3,3,4")));
		});

		It("leaves an open shape open and keeps authored texture V", [this]()
		{
			const FNiagaraRibbonShapePoint Points[] =
			{
				MakePoint(FVector2f(-1.0f, 0.0f), FVector2f::ZeroVector, 0.0f),
				MakePoint(FVector2f(0.0f, 1.0f), FVector2f::ZeroVector, 0.2f),
				MakePoint(FVector2f(1.0f, 0.0f), FVector2f::ZeroVector, 0.9f),
			};
			FNiagaraRibbonShapeGeometryData State;
			FRibbonShapeGenerators::GenerateShapeStateCustom(State, Points, false, false);

			TestCommonInvariants(TEXT("Custom open"), State, 3, 2);
			TestTrue(TEXT("Without material backface culling the custom shape is two sided"), State.bDisableBackfaceCulling);
			if (State.SliceVertexData.Num() == 3)
			{
				for (int32 i = 0; i < 3; ++i)
				{
					TestVector(FString::Printf(TEXT("Custom open vertex %d position"), i), State.SliceVertexData[i].Position, Points[i].Position);
					TestEqual(FString::Printf(TEXT("Custom open vertex %d keeps its authored texture V"), i), State.SliceVertexData[i].TextureV, Points[i].TextureV, Tolerance);
				}
			}
			TestEqual(TEXT("Open custom edges do not wrap"), FString::JoinBy(State.SliceTriangleToVertexIds, TEXT(","), [](uint32 Id) { return FString::FromInt(Id); }), FString(TEXT("0,1,1,2")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
