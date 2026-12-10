// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Count.h"
#include "AssetCompilingManager.h"
#include "IMaterialBakingModule.h"
#include "MaterialBakingStructures.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "MeshDescription.h"
#include "Modules/ModuleManager.h"
#include "StaticMeshAttributes.h"
#include "StaticMeshOperations.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MaterialBaking::Tests
{
	constexpr int32 BakeSize = 32;
	constexpr float ColorTolerance = 0.02f;

	// Texels away from the borders of the bake, spread over the quad.
	const FIntPoint SampleTexels[] = { FIntPoint(4, 6), FIntPoint(16, 16), FIntPoint(27, 9), FIntPoint(10, 29) };

	struct FTransformCase
	{
		const TCHAR* Name;
		FRotator Rotation;
		FVector Scale;
	};

	const FTransformCase TransformCases[] =
	{
		{ TEXT("unit scale"), FRotator(0.0, 90.0, 0.0), FVector(1.0, 1.0, 1.0) },
		{ TEXT("uniform scale 2"), FRotator(0.0, 90.0, 0.0), FVector(2.0, 2.0, 2.0) },
		{ TEXT("uniform scale 0.5"), FRotator(0.0, 90.0, 0.0), FVector(0.5, 0.5, 0.5) },
		{ TEXT("non-uniform scale"), FRotator(0.0, 90.0, 0.0), FVector(1.0, 1.0, 3.0) },
		{ TEXT("mirrored"), FRotator(0.0, 90.0, 0.0), FVector(-1.0, 1.0, 1.0) },
		{ TEXT("rolled"), FRotator(0.0, 0.0, 90.0), FVector(1.0, 1.0, 1.0) },
		{ TEXT("pitched, yawed and rolled"), FRotator(30.0, 45.0, 60.0), FVector(2.0, 2.0, 2.0) },
	};

	FTransform MakeTransform(const FTransformCase& TransformCase)
	{
		return FTransform(TransformCase.Rotation, FVector(1000.0, 2000.0, 300.0), TransformCase.Scale);
	}

	/** The renderer rotates the tangent basis without letting the scale skew it, while a negative scale still mirrors it. */
	FVector GetExpectedWorldDirection(const FTransformCase& TransformCase, const FVector& LocalDirection)
	{
		return TransformCase.Rotation.RotateVector(LocalDirection * TransformCase.Scale.GetSignVector());
	}

	FVector2f GetTexelCenterUV(const FIntPoint& Texel)
	{
		return FVector2f((Texel.X + 0.5f) / BakeSize, (Texel.Y + 0.5f) / BakeSize);
	}

	FLinearColor UnitVectorToColor(const FVector& UnitVector)
	{
		return FLinearColor(0.5f + 0.5f * (float)UnitVector.X, 0.5f + 0.5f * (float)UnitVector.Y, 0.5f + 0.5f * (float)UnitVector.Z);
	}

	/**
	 * A quad tilted around its Y axis, so that its normal is not aligned with any local axis, whose UVs cover the whole bake.
	 * At UV (U, V) its local position is (80 U, 100 V, 60 U). Tangent (0.8, 0, 0.6), binormal (0, 1, 0), normal (-0.6, 0, 0.8).
	 */
	FMeshDescription CreateTiltedQuad()
	{
		FMeshDescription MeshDescription;
		FStaticMeshAttributes Attributes(MeshDescription);
		Attributes.Register();
		Attributes.GetVertexInstanceUVs().SetNumChannels(1);

		const FPolygonGroupID PolygonGroupID = MeshDescription.CreatePolygonGroup();

		// The quad is split along lines that do not fall on round fractions. Vertices at 0 and 1 land on positions of the bake
		// that go through transforms without any rounding, which real meshes do not.
		const float GridLines[] = { 0.0f, 0.23f, 0.51f, 0.77f, 1.0f };
		constexpr int32 NumGridLines = UE_ARRAY_COUNT(GridLines);

		FVertexInstanceID GridCorners[NumGridLines][NumGridLines];
		for (int32 Y = 0; Y < NumGridLines; ++Y)
		{
			for (int32 X = 0; X < NumGridLines; ++X)
			{
				const FVector2f UV(GridLines[X], GridLines[Y]);
				const FVertexID VertexID = MeshDescription.CreateVertex();
				Attributes.GetVertexPositions()[VertexID] = FVector3f(80.0f * UV.X, 100.0f * UV.Y, 60.0f * UV.X);

				const FVertexInstanceID VertexInstanceID = MeshDescription.CreateVertexInstance(VertexID);
				Attributes.GetVertexInstanceUVs().Set(VertexInstanceID, 0, UV);
				Attributes.GetVertexInstanceTangents()[VertexInstanceID] = FVector3f(0.8f, 0.0f, 0.6f);
				Attributes.GetVertexInstanceNormals()[VertexInstanceID] = FVector3f(-0.6f, 0.0f, 0.8f);
				Attributes.GetVertexInstanceBinormalSigns()[VertexInstanceID] = 1.0f;
				Attributes.GetVertexInstanceColors()[VertexInstanceID] = FVector4f(1.0f, 1.0f, 1.0f, 1.0f);
				GridCorners[Y][X] = VertexInstanceID;
			}
		}

		for (int32 Y = 0; Y + 1 < NumGridLines; ++Y)
		{
			for (int32 X = 0; X + 1 < NumGridLines; ++X)
			{
				const FVertexInstanceID FirstTriangle[3] = { GridCorners[Y][X], GridCorners[Y][X + 1], GridCorners[Y + 1][X] };
				const FVertexInstanceID SecondTriangle[3] = { GridCorners[Y + 1][X], GridCorners[Y][X + 1], GridCorners[Y + 1][X + 1] };
				MeshDescription.CreateTriangle(PolygonGroupID, FirstTriangle);
				MeshDescription.CreateTriangle(PolygonGroupID, SecondTriangle);
			}
		}

		return MeshDescription;
	}

	template <typename ExpressionType>
	ExpressionType* AddExpression(UMaterial* Material)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(Material);
		Material->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
		return Expression;
	}

	/** Adds Input * 0.5 + 0.5, which maps a unit vector to a color. */
	UMaterialExpression* AddUnitVectorToColor(UMaterial* Material, UMaterialExpression* Input)
	{
		UMaterialExpressionMultiply* Multiply = AddExpression<UMaterialExpressionMultiply>(Material);
		Multiply->A.Connect(0, Input);
		Multiply->ConstB = 0.5f;

		UMaterialExpressionAdd* Add = AddExpression<UMaterialExpressionAdd>(Material);
		Add->A.Connect(0, Multiply);
		Add->ConstB = 0.5f;
		return Add;
	}

	/** Creates a compiled transient material whose base color is the expression returned by BuildBaseColor. */
	TStrongObjectPtr<UMaterial> CreateBaseColorMaterial(TFunctionRef<UMaterialExpression*(UMaterial*)> BuildBaseColor)
	{
		TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage()));
		Material->GetEditorOnlyData()->BaseColor.Connect(0, BuildBaseColor(Material.Get()));
		Material->PostEditChange();
		FAssetCompilingManager::Get().FinishAllCompilation();
		return Material;
	}

	/**
	 * Bakes the base color of Material using MeshData, which is expected to cover the whole bake, and returns the baked texels
	 * in linear space.
	 */
	bool BakeBaseColor(FAutomationTestBase& Test, const TCHAR* CaseName, UMaterialInterface* Material, FMeshData& MeshData, TArray<FLinearColor>& OutTexels)
	{
		FMaterialData MaterialData;
		MaterialData.Material = Material;
		MaterialData.PropertySizes.Add(MP_BaseColor, FIntPoint(BakeSize, BakeSize));
		// Keep every baked texel as rendered
		MaterialData.bPerformBorderSmear = false;
		MaterialData.bPerformShrinking = false;

		TArray<FMaterialData*> MaterialSettings = { &MaterialData };
		TArray<FMeshData*> MeshSettings = { &MeshData };
		TArray<FBakeOutput> Outputs;
		IMaterialBakingModule& Module = FModuleManager::LoadModuleChecked<IMaterialBakingModule>("MaterialBaking");
		Module.BakeMaterials(MaterialSettings, MeshSettings, Outputs);

		const TArray<FColor>* BakedColors = Outputs.Num() == 1 ? Outputs[0].PropertyData.Find(MP_BaseColor) : nullptr;
		if (BakedColors == nullptr || BakedColors->Num() != BakeSize * BakeSize)
		{
			Test.AddError(FString::Printf(TEXT("%s: the bake did not output a base color texture of the requested size"), CaseName));
			return false;
		}

		// Texels the mesh was not rendered to keep the background color, and would later be filled from their neighbors
		const int32 NumUnrenderedTexels = Algo::Count(*BakedColors, MaterialData.BackgroundColor);
		if (NumUnrenderedTexels > 0)
		{
			Test.AddError(FString::Printf(TEXT("%s: %d of %d texels were not rendered"), CaseName, NumUnrenderedTexels, BakedColors->Num()));
			return false;
		}

		const bool bIsLinear = Outputs[0].PropertyIsLinearColor.FindRef(MP_BaseColor);
		OutTexels.Reset(BakedColors->Num());
		for (const FColor& BakedColor : *BakedColors)
		{
			OutTexels.Add(bIsLinear ? BakedColor.ReinterpretAsLinear() : FLinearColor(BakedColor));
		}
		return true;
	}

	/**
	 * Bakes the base color of Material over LocalMesh placed in the world by LocalToWorld. The baker is fed the way mesh merging
	 * and the exporters feed it for a component: a world space mesh description along with the component's transform and bounds.
	 */
	bool BakeBaseColorOnMesh(FAutomationTestBase& Test, const TCHAR* CaseName, UMaterialInterface* Material, const FMeshDescription& LocalMesh, const FTransform& LocalToWorld, TArray<FLinearColor>& OutTexels)
	{
		FMeshDescription WorldMesh = LocalMesh;
		FStaticMeshOperations::ApplyTransform(WorldMesh, LocalToWorld);

		FMeshData MeshData;
		MeshData.MeshDescription = &WorldMesh;
		MeshData.MaterialIndices.Add(0);
		MeshData.bMirrored = LocalToWorld.GetDeterminant() < 0.0;

		const FBoxSphereBounds LocalBounds = LocalMesh.GetBounds();
		MeshData.PrimitiveData = FPrimitiveData(LocalBounds);
		MeshData.PrimitiveData->LocalToWorld = LocalToWorld.ToMatrixWithScale();
		MeshData.PrimitiveData->WorldBounds = LocalBounds.TransformBy(LocalToWorld);

		return BakeBaseColor(Test, CaseName, Material, MeshData, OutTexels);
	}

	void TestTexel(FAutomationTestBase& Test, const TCHAR* CaseName, const TArray<FLinearColor>& Texels, const FIntPoint& Texel, const FLinearColor& Expected)
	{
		const FLinearColor& Baked = Texels[Texel.Y * BakeSize + Texel.X];
		const bool bIsNear = FMath::Abs(Baked.R - Expected.R) <= ColorTolerance && FMath::Abs(Baked.G - Expected.G) <= ColorTolerance && FMath::Abs(Baked.B - Expected.B) <= ColorTolerance;
		if (!bIsNear)
		{
			Test.AddError(FString::Printf(TEXT("%s: texel (%d, %d) baked (%.3f, %.3f, %.3f), expected (%.3f, %.3f, %.3f)"), CaseName, Texel.X, Texel.Y, Baked.R, Baked.G, Baked.B, Expected.R, Expected.G, Expected.B));
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMaterialBakingMeshDataLocalPositionTest,
	"MaterialBaking.MeshData.LocalPosition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMaterialBakingMeshDataLocalPositionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialBaking::Tests;

	TStrongObjectPtr<UMaterial> Material = CreateBaseColorMaterial([](UMaterial* InMaterial)
	{
		UMaterialExpressionDivide* Divide = AddExpression<UMaterialExpressionDivide>(InMaterial);
		Divide->A.Connect(0, AddExpression<UMaterialExpressionLocalPosition>(InMaterial));
		Divide->ConstB = 100.0f;
		return Divide;
	});

	const FMeshDescription Quad = CreateTiltedQuad();
	auto TestPlacement = [this, &Material, &Quad](const TCHAR* Name, const FTransform& LocalToWorld)
	{
		TArray<FLinearColor> Texels;
		if (BakeBaseColorOnMesh(*this, Name, Material.Get(), Quad, LocalToWorld, Texels))
		{
			for (const FIntPoint& Texel : SampleTexels)
			{
				// The local position does not depend on where the quad is in the world
				const FVector2f UV = GetTexelCenterUV(Texel);
				TestTexel(*this, Name, Texels, Texel, FLinearColor(0.8f * UV.X, UV.Y, 0.6f * UV.X));
			}
		}
	};

	for (const FTransformCase& TransformCase : TransformCases)
	{
		TestPlacement(TransformCase.Name, MakeTransform(TransformCase));
	}

	// As far from the origin as the edge of a large world, where single precision only resolves hundredths of a unit
	TestPlacement(TEXT("far from origin"), FTransform(FRotator(0.0, 90.0, 0.0), FVector(200000.0, -150000.0, 10000.0), FVector(2.0)));

	// Non-axis-aligned rotations far from the origin test quantization error when the vertex factory compresses LocalToWorld
	TestPlacement(TEXT("far from origin, rotated"), FTransform(FRotator(30.0, 45.0, 60.0), FVector(200000.0, -150000.0, 10000.0), FVector(2.0)));
	TestPlacement(TEXT("far from origin, pitched"), FTransform(FRotator(-51.055, 180.0, 180.0), FVector(-108360.4, -25710.0, -190.9), FVector(1.0)));

	// Strongly anisotropic scale tests shared-exponent scale quantization in compressed transforms
	TestPlacement(TEXT("anisotropic scale, rotated"), FTransform(FRotator(30.0, 45.0, 60.0), FVector(1000.0, 2000.0, 300.0), FVector(500.0, 500.0, 0.05)));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMaterialBakingMeshDataWorldPositionTest,
	"MaterialBaking.MeshData.WorldPosition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMaterialBakingMeshDataWorldPositionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialBaking::Tests;

	// With the "uniform scale 2" transform, the quad's world position at UV (U, V) is (1000 - 200 V, 2000 + 160 U, 300 + 120 U)
	TStrongObjectPtr<UMaterial> Material = CreateBaseColorMaterial([](UMaterial* InMaterial)
	{
		UMaterialExpressionConstant3Vector* Origin = AddExpression<UMaterialExpressionConstant3Vector>(InMaterial);
		Origin->Constant = FLinearColor(800.0f, 2000.0f, 300.0f);

		UMaterialExpressionSubtract* Subtract = AddExpression<UMaterialExpressionSubtract>(InMaterial);
		Subtract->A.Connect(0, AddExpression<UMaterialExpressionWorldPosition>(InMaterial));
		Subtract->B.Connect(0, Origin);

		UMaterialExpressionDivide* Divide = AddExpression<UMaterialExpressionDivide>(InMaterial);
		Divide->A.Connect(0, Subtract);
		Divide->ConstB = 200.0f;
		return Divide;
	});

	const FTransformCase& TransformCase = TransformCases[1];
	TArray<FLinearColor> Texels;
	if (BakeBaseColorOnMesh(*this, TransformCase.Name, Material.Get(), CreateTiltedQuad(), MakeTransform(TransformCase), Texels))
	{
		for (const FIntPoint& Texel : SampleTexels)
		{
			const FVector2f UV = GetTexelCenterUV(Texel);
			TestTexel(*this, TransformCase.Name, Texels, Texel, FLinearColor(1.0f - UV.Y, 0.8f * UV.X, 0.6f * UV.X));
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMaterialBakingMeshDataVertexNormalTest,
	"MaterialBaking.MeshData.VertexNormal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMaterialBakingMeshDataVertexNormalTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialBaking::Tests;

	TStrongObjectPtr<UMaterial> Material = CreateBaseColorMaterial([](UMaterial* InMaterial)
	{
		return AddUnitVectorToColor(InMaterial, AddExpression<UMaterialExpressionVertexNormalWS>(InMaterial));
	});

	const FMeshDescription Quad = CreateTiltedQuad();
	for (const FTransformCase& TransformCase : TransformCases)
	{
		TArray<FLinearColor> Texels;
		if (BakeBaseColorOnMesh(*this, TransformCase.Name, Material.Get(), Quad, MakeTransform(TransformCase), Texels))
		{
			for (const FIntPoint& Texel : SampleTexels)
			{
				TestTexel(*this, TransformCase.Name, Texels, Texel, UnitVectorToColor(GetExpectedWorldDirection(TransformCase, FVector(-0.6, 0.0, 0.8))));
			}
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMaterialBakingMeshDataTangentToWorldTest,
	"MaterialBaking.MeshData.TangentToWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMaterialBakingMeshDataTangentToWorldTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialBaking::Tests;

	// Transforms the tangent space binormal axis to world space
	TStrongObjectPtr<UMaterial> Material = CreateBaseColorMaterial([](UMaterial* InMaterial)
	{
		UMaterialExpressionConstant3Vector* BinormalAxis = AddExpression<UMaterialExpressionConstant3Vector>(InMaterial);
		BinormalAxis->Constant = FLinearColor(0.0f, 1.0f, 0.0f);

		UMaterialExpressionTransform* Transform = AddExpression<UMaterialExpressionTransform>(InMaterial);
		Transform->Input.Connect(0, BinormalAxis);
		Transform->TransformSourceType = TRANSFORMSOURCE_Tangent;
		Transform->TransformType = TRANSFORM_World;
		return AddUnitVectorToColor(InMaterial, Transform);
	});

	const FMeshDescription Quad = CreateTiltedQuad();
	for (const FTransformCase& TransformCase : TransformCases)
	{
		TArray<FLinearColor> Texels;
		if (BakeBaseColorOnMesh(*this, TransformCase.Name, Material.Get(), Quad, MakeTransform(TransformCase), Texels))
		{
			for (const FIntPoint& Texel : SampleTexels)
			{
				// The quad's binormal is its local Y axis
				TestTexel(*this, TransformCase.Name, Texels, Texel, UnitVectorToColor(GetExpectedWorldDirection(TransformCase, FVector(0.0, 1.0, 0.0))));
			}
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMaterialBakingQuadVertexNormalTest,
	"MaterialBaking.Quad.VertexNormal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMaterialBakingQuadVertexNormalTest::RunTest(const FString& Parameters)
{
	using namespace UE::MaterialBaking::Tests;

	TStrongObjectPtr<UMaterial> Material = CreateBaseColorMaterial([](UMaterial* InMaterial)
	{
		return AddUnitVectorToColor(InMaterial, AddExpression<UMaterialExpressionVertexNormalWS>(InMaterial));
	});

	// Without a mesh the baker renders a flat quad, which faces +Z wherever the primitive is in the world
	const FLinearColor ExpectedColor = UnitVectorToColor(FVector(0.0, 0.0, 1.0));

	for (const FTransformCase& TransformCase : TransformCases)
	{
		FMeshData MeshData;
		MeshData.PrimitiveData = FPrimitiveData();
		MeshData.PrimitiveData->LocalToWorld = MakeTransform(TransformCase).ToMatrixWithScale();

		TArray<FLinearColor> Texels;
		if (BakeBaseColor(*this, TransformCase.Name, Material.Get(), MeshData, Texels))
		{
			for (const FIntPoint& Texel : SampleTexels)
			{
				TestTexel(*this, TransformCase.Name, Texels, Texel, ExpectedColor);
			}
		}
	}

	{
		FMeshData MeshData;
		MeshData.PrimitiveData = FPrimitiveData();
		MeshData.PrimitiveData->LocalToWorld = FTransform(FRotator(-51.055, 180.0, 180.0), FVector(-108360.4, -25710.0, -190.9), FVector(1.0)).ToMatrixWithScale();

		TArray<FLinearColor> Texels;
		if (BakeBaseColor(*this, TEXT("far from origin, pitched"), Material.Get(), MeshData, Texels))
		{
			for (const FIntPoint& Texel : SampleTexels)
			{
				TestTexel(*this, TEXT("far from origin, pitched"), Texels, Texel, ExpectedColor);
			}
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
