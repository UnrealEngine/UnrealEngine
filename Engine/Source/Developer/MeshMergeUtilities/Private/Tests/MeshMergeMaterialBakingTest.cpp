// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "RenderCooker/TextureBuildData.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetCompilingManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "IMeshMergeUtilities.h"
#include "Materials/MaterialBuildData.h"
#include "MaterialUtilities.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionBounds.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionObjectBounds.h"
#include "Materials/MaterialExpressionObjectLocalBounds.h"
#include "Materials/MaterialExpressionObjectOrientation.h"
#include "Materials/MaterialExpressionObjectPositionWS.h"
#include "Materials/MaterialExpressionObjectRadius.h"
#include "Materials/MaterialExpressionPreSkinnedLocalBounds.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "MeshMerge/MeshMergingSettings.h"
#include "MeshMergeModule.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "StaticMeshAttributes.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace UE::MeshMergeUtilities::Tests
{
	constexpr int32 BakeSize = 256;
	constexpr float ColorTolerance = 0.03f;

	// Output indices of the Object Local Bounds expression
	constexpr int32 LocalBoundsExtentsOutputIndex = 1;
	constexpr int32 LocalBoundsMinOutputIndex = 2;

	struct FUVLayoutCase
	{
		const TCHAR* Name;
		bool bReuseMeshLightmapUVs;
	};

	// The merge bakes either into the source meshes' lightmap UVs or into UVs it generates for the whole merged mesh
	const FUVLayoutCase UVLayoutCases[] =
	{
		{ TEXT("mesh lightmap UVs"), true },
		{ TEXT("generated UVs"), false },
	};

	struct FTransformCase
	{
		const TCHAR* Name;
		FRotator Rotation;
		FVector Location;
		FVector Scale;
	};

	const FTransformCase TransformCases[] =
	{
		{ TEXT("unit scale"), FRotator(0.0, 90.0, 0.0), FVector(1000.0, 2000.0, 300.0), FVector(1.0, 1.0, 1.0) },
		{ TEXT("uniform scale 2"), FRotator(0.0, 90.0, 0.0), FVector(1000.0, 2000.0, 300.0), FVector(2.0, 2.0, 2.0) },
		{ TEXT("non-uniform scale"), FRotator(0.0, 90.0, 0.0), FVector(1000.0, 2000.0, 300.0), FVector(1.0, 2.0, 3.0) },
		{ TEXT("mirrored"), FRotator(0.0, 90.0, 0.0), FVector(1000.0, 2000.0, 300.0), FVector(-1.0, 1.0, 1.0) },
		{ TEXT("rolled"), FRotator(0.0, 0.0, 90.0), FVector(1000.0, 2000.0, 300.0), FVector(2.0, 2.0, 2.0) },
		{ TEXT("rolled at ground level"), FRotator(0.0, 0.0, 90.0), FVector(1000.0, 0.0, 0.0), FVector(2.0, 2.0, 2.0) },
		{ TEXT("pitched, yawed and rolled"), FRotator(30.0, 45.0, 60.0), FVector(1000.0, 2000.0, 300.0), FVector(2.0, 2.0, 2.0) },
	};

	FTransform MakeTransform(const FTransformCase& TransformCase)
	{
		return FTransform(TransformCase.Rotation, TransformCase.Location, TransformCase.Scale);
	}

	FLinearColor UnitVectorToColor(const FVector& UnitVector)
	{
		return FLinearColor(0.5f + 0.5f * (float)UnitVector.X, 0.5f + 0.5f * (float)UnitVector.Y, 0.5f + 0.5f * (float)UnitVector.Z);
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

	/** Creates a material whose base color is the "Extents" output of a bounds expression, divided by 400. */
	template <typename BoundsExpressionType>
	TStrongObjectPtr<UMaterial> CreateBoundsExtentsMaterial()
	{
		return CreateBaseColorMaterial([](UMaterial* InMaterial)
		{
			UMaterialExpressionDivide* Divide = AddExpression<UMaterialExpressionDivide>(InMaterial);
			Divide->A.Connect(LocalBoundsExtentsOutputIndex, AddExpression<BoundsExpressionType>(InMaterial));
			Divide->ConstB = 400.0f;
			return Divide;
		});
	}

	/** Creates a component using the engine cube, which is 100 units wide and centered on its origin. */
	TStrongObjectPtr<UStaticMeshComponent> CreateCubeComponent(const FTransform& Transform, UMaterialInterface* Material)
	{
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));

		TStrongObjectPtr<UStaticMeshComponent> Component(NewObject<UStaticMeshComponent>(GetTransientPackage()));
		Component->SetStaticMesh(Cube);
		Component->SetMaterial(0, Material);
		Component->SetWorldTransform(Transform);
		// The component is not registered, so nothing else refreshes the transform and bounds the merge reads
		Component->UpdateComponentToWorld();
		Component->UpdateBounds();
		return Component;
	}

	/** A point on the surface of the merged mesh, along with the base color baked for it. */
	struct FSurfaceSample
	{
		FVector Position;
		FVector Normal;
		FVector Binormal;
		FLinearColor BakedColor;
	};

	/**
	 * Merges Components the way the HLOD builder does, with their materials baked into a single one, and samples the baked base
	 * color at the centroid of every triangle of the merged mesh. The merged mesh stays in world space.
	 */
	bool MergeAndSample(FAutomationTestBase& Test, TConstArrayView<TStrongObjectPtr<UStaticMeshComponent>> Components, const FUVLayoutCase& UVLayoutCase, TArray<FSurfaceSample>& OutSamples)
	{
		FMeshMergingSettings Settings;
		Settings.bMergeMaterials = true;
		Settings.bReuseMeshLightmapUVs = UVLayoutCase.bReuseMeshLightmapUVs;
		Settings.LODSelectionType = EMeshLODSelectionType::SpecificLOD;
		Settings.SpecificLOD = 0;
		Settings.PivotType = EMeshMergePivotType::WorldOrigin;
		Settings.MaterialSettings.TextureSize = FIntPoint(BakeSize, BakeSize);
		Settings.MaterialSettings.bNormalMap = false;

		TArray<UPrimitiveComponent*> ComponentsToMerge;
		for (const TStrongObjectPtr<UStaticMeshComponent>& Component : Components)
		{
			if (Component->GetStaticMesh() == nullptr)
			{
				Test.AddError(TEXT("The engine cube mesh could not be loaded"));
				return false;
			}
			ComponentsToMerge.Add(Component.Get());
		}

		TArray<UObject*> MergedAssets;
		FVector MergedLocation = FVector::ZeroVector;
		const IMeshMergeUtilities& MeshMergeUtilities = FModuleManager::Get().LoadModuleChecked<IMeshMergeModule>("MeshMergeUtilities").GetUtilities();
		MeshMergeUtilities.MergeComponentsToStaticMesh(ComponentsToMerge, nullptr, Settings, nullptr, GetTransientPackage(), TEXT("MeshMergeMaterialBakingTest"), MergedAssets, MergedLocation, 1.0f, true);

		ON_SCOPE_EXIT
		{
			for (UObject* MergedAsset : MergedAssets)
			{
				MergedAsset->ClearFlags(RF_Public | RF_Standalone);
			}
		};

		UStaticMesh* MergedMesh = nullptr;
		UMaterialInstanceConstant* MergedMaterial = nullptr;
		for (UObject* MergedAsset : MergedAssets)
		{
			MergedMesh = MergedMesh ? MergedMesh : Cast<UStaticMesh>(MergedAsset);
			MergedMaterial = MergedMaterial ? MergedMaterial : Cast<UMaterialInstanceConstant>(MergedAsset);
		}

		const FMeshDescription* MergedMeshDescription = MergedMesh ? MergedMesh->GetMeshDescription(0) : nullptr;
		if (MergedMeshDescription == nullptr || MergedMaterial == nullptr)
		{
			Test.AddError(FString::Printf(TEXT("%s: the merge did not output a mesh and a baked material"), UVLayoutCase.Name));
			return false;
		}

		// The baked base color is either a texture or, when it is the same everywhere, a constant
		const FString TextureParameterName = FMaterialUtilities::GetFlattenMaterialTextureName(EFlattenMaterialProperties::Diffuse, MergedMaterial);
		const FString ConstantParameterName = TextureParameterName.LeftChop(FCString::Strlen(TEXT("Texture"))) + TEXT("Const");

		FIntPoint BaseColorSize(1, 1);
		TArray<FLinearColor> BaseColorTexels;
		UTexture* BaseColorTexture = nullptr;
		if (MergedMaterial->GetTextureParameterValue(FName(*TextureParameterName), BaseColorTexture, /*bOveriddenOnly=*/ true) && BaseColorTexture != nullptr)
		{
			TArray64<uint8> MipData;
			if (BaseColorTexture->GetPartial<FTextureBuildData>().Source.GetFormat() != TSF_BGRA8 || !BaseColorTexture->GetPartial<FTextureBuildData>().Source.GetMipData(MipData, 0))
			{
				Test.AddError(FString::Printf(TEXT("%s: the baked base color texture could not be read"), UVLayoutCase.Name));
				return false;
			}

			BaseColorSize = FIntPoint(BaseColorTexture->GetPartial<FTextureBuildData>().Source.GetSizeX(), BaseColorTexture->GetPartial<FTextureBuildData>().Source.GetSizeY());
			BaseColorTexels.Reserve(BaseColorSize.X * BaseColorSize.Y);
			for (int64 ByteIndex = 0; ByteIndex + 3 < MipData.Num(); ByteIndex += 4)
			{
				const FColor Texel(MipData[ByteIndex + 2], MipData[ByteIndex + 1], MipData[ByteIndex], MipData[ByteIndex + 3]);
				BaseColorTexels.Add(BaseColorTexture->SRGB ? FLinearColor(Texel) : Texel.ReinterpretAsLinear());
			}
		}
		else
		{
			// A constant black base color leaves the parameter at its default, which is black as well
			FLinearColor BaseColorConstant = FLinearColor::Black;
			MergedMaterial->GetVectorParameterValue(FName(*ConstantParameterName), BaseColorConstant, /*bOveriddenOnly=*/ true);
			BaseColorTexels.Add(BaseColorConstant);
		}

		FStaticMeshConstAttributes Attributes(*MergedMeshDescription);
		TVertexAttributesConstRef<FVector3f> VertexPositions = Attributes.GetVertexPositions();
		TVertexInstanceAttributesConstRef<FVector2f> VertexInstanceUVs = Attributes.GetVertexInstanceUVs();
		TVertexInstanceAttributesConstRef<FVector3f> VertexInstanceNormals = Attributes.GetVertexInstanceNormals();
		TVertexInstanceAttributesConstRef<FVector3f> VertexInstanceTangents = Attributes.GetVertexInstanceTangents();
		TVertexInstanceAttributesConstRef<float> VertexInstanceBinormalSigns = Attributes.GetVertexInstanceBinormalSigns();

		OutSamples.Reset();
		for (const FTriangleID TriangleID : MergedMeshDescription->Triangles().GetElementIDs())
		{
			TArrayView<const FVertexInstanceID> Corners = MergedMeshDescription->GetTriangleVertexInstances(TriangleID);

			FVector CentroidPosition = FVector::ZeroVector;
			FVector2f CentroidUV = FVector2f::ZeroVector;
			for (const FVertexInstanceID Corner : Corners)
			{
				CentroidPosition += FVector(VertexPositions[MergedMeshDescription->GetVertexInstanceVertex(Corner)]) / 3.0;
				CentroidUV += VertexInstanceUVs.Get(Corner, 0) / 3.0f;
			}

			const int32 TexelX = FMath::Clamp(FMath::FloorToInt32(CentroidUV.X * BaseColorSize.X), 0, BaseColorSize.X - 1);
			const int32 TexelY = FMath::Clamp(FMath::FloorToInt32(CentroidUV.Y * BaseColorSize.Y), 0, BaseColorSize.Y - 1);

			// The cube's faces are flat, any corner carries the tangent basis of the whole triangle
			const FVector3f Normal = VertexInstanceNormals[Corners[0]];
			const FVector3f Tangent = VertexInstanceTangents[Corners[0]];

			FSurfaceSample& Sample = OutSamples.AddDefaulted_GetRef();
			Sample.Position = CentroidPosition + MergedLocation;
			Sample.Normal = FVector(Normal);
			Sample.Binormal = FVector(FVector3f::CrossProduct(Normal, Tangent) * VertexInstanceBinormalSigns[Corners[0]]);
			Sample.BakedColor = BaseColorTexels[TexelY * BaseColorSize.X + TexelX];
		}

		if (OutSamples.IsEmpty())
		{
			Test.AddError(FString::Printf(TEXT("%s: the merged mesh has no triangles"), UVLayoutCase.Name));
			return false;
		}
		return true;
	}

	void TestSample(FAutomationTestBase& Test, const FString& CaseName, const FSurfaceSample& Sample, const FLinearColor& Expected)
	{
		const FLinearColor& Baked = Sample.BakedColor;
		const bool bIsNear = FMath::Abs(Baked.R - Expected.R) <= ColorTolerance && FMath::Abs(Baked.G - Expected.G) <= ColorTolerance && FMath::Abs(Baked.B - Expected.B) <= ColorTolerance;
		if (!bIsNear)
		{
			Test.AddError(FString::Printf(TEXT("%s: at %s baked (%.3f, %.3f, %.3f), expected (%.3f, %.3f, %.3f)"), *CaseName, *Sample.Position.ToCompactString(), Baked.R, Baked.G, Baked.B, Expected.R, Expected.G, Expected.B));
		}
	}

	FString MakeCaseName(const FUVLayoutCase& UVLayoutCase, const TCHAR* Name)
	{
		return FString::Printf(TEXT("%s, %s"), Name, UVLayoutCase.Name);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMeshMergeMaterialBakingLocalPositionTest,
	"MeshMerge.MaterialBaking.LocalPosition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMeshMergeMaterialBakingLocalPositionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshMergeUtilities::Tests;

	// Position within the local bounds, each axis going from 0 to 1
	TStrongObjectPtr<UMaterial> Material = CreateBaseColorMaterial([](UMaterial* InMaterial)
	{
		UMaterialExpressionObjectLocalBounds* LocalBounds = AddExpression<UMaterialExpressionObjectLocalBounds>(InMaterial);

		UMaterialExpressionSubtract* Subtract = AddExpression<UMaterialExpressionSubtract>(InMaterial);
		Subtract->A.Connect(0, AddExpression<UMaterialExpressionLocalPosition>(InMaterial));
		Subtract->B.Connect(LocalBoundsMinOutputIndex, LocalBounds);

		UMaterialExpressionDivide* Divide = AddExpression<UMaterialExpressionDivide>(InMaterial);
		Divide->A.Connect(0, Subtract);
		Divide->B.Connect(LocalBoundsExtentsOutputIndex, LocalBounds);
		return Divide;
	});

	for (const FUVLayoutCase& UVLayoutCase : UVLayoutCases)
	{
		for (const FTransformCase& TransformCase : TransformCases)
		{
			const FTransform Transform = MakeTransform(TransformCase);
			const TStrongObjectPtr<UStaticMeshComponent> Components[] = { CreateCubeComponent(Transform, Material.Get()) };

			TArray<FSurfaceSample> Samples;
			if (MergeAndSample(*this, Components, UVLayoutCase, Samples))
			{
				for (const FSurfaceSample& Sample : Samples)
				{
					// The cube spans -50 to 50 on each local axis
					const FVector LocalPosition = Transform.InverseTransformPosition(Sample.Position);
					const FLinearColor Expected((float)(LocalPosition.X + 50.0) / 100.0f, (float)(LocalPosition.Y + 50.0) / 100.0f, (float)(LocalPosition.Z + 50.0) / 100.0f);
					TestSample(*this, MakeCaseName(UVLayoutCase, TransformCase.Name), Sample, Expected);
				}
			}
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMeshMergeMaterialBakingVertexNormalTest,
	"MeshMerge.MaterialBaking.VertexNormal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMeshMergeMaterialBakingVertexNormalTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshMergeUtilities::Tests;

	TStrongObjectPtr<UMaterial> Material = CreateBaseColorMaterial([](UMaterial* InMaterial)
	{
		return AddUnitVectorToColor(InMaterial, AddExpression<UMaterialExpressionVertexNormalWS>(InMaterial));
	});

	for (const FUVLayoutCase& UVLayoutCase : UVLayoutCases)
	{
		for (const FTransformCase& TransformCase : TransformCases)
		{
			const TStrongObjectPtr<UStaticMeshComponent> Components[] = { CreateCubeComponent(MakeTransform(TransformCase), Material.Get()) };

			TArray<FSurfaceSample> Samples;
			if (MergeAndSample(*this, Components, UVLayoutCase, Samples))
			{
				for (const FSurfaceSample& Sample : Samples)
				{
					TestSample(*this, MakeCaseName(UVLayoutCase, TransformCase.Name), Sample, UnitVectorToColor(Sample.Normal));
				}
			}
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMeshMergeMaterialBakingTangentToWorldTest,
	"MeshMerge.MaterialBaking.TangentToWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMeshMergeMaterialBakingTangentToWorldTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshMergeUtilities::Tests;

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

	for (const FUVLayoutCase& UVLayoutCase : UVLayoutCases)
	{
		for (const FTransformCase& TransformCase : TransformCases)
		{
			const TStrongObjectPtr<UStaticMeshComponent> Components[] = { CreateCubeComponent(MakeTransform(TransformCase), Material.Get()) };

			TArray<FSurfaceSample> Samples;
			if (MergeAndSample(*this, Components, UVLayoutCase, Samples))
			{
				for (const FSurfaceSample& Sample : Samples)
				{
					TestSample(*this, MakeCaseName(UVLayoutCase, TransformCase.Name), Sample, UnitVectorToColor(Sample.Binormal));
				}
			}
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMeshMergeMaterialBakingObjectLocalBoundsTest,
	"MeshMerge.MaterialBaking.ObjectLocalBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMeshMergeMaterialBakingObjectLocalBoundsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshMergeUtilities::Tests;

	// The engine's ObjectLocalBounds material function reads the bounds this way
	TStrongObjectPtr<UMaterial> CustomExpressionMaterial = CreateBaseColorMaterial([](UMaterial* InMaterial)
	{
		UMaterialExpressionCustom* Custom = AddExpression<UMaterialExpressionCustom>(InMaterial);
		Custom->Inputs.Empty();
		Custom->OutputType = CMOT_Float3;
		Custom->Code = TEXT("return (GetPrimitiveData(Parameters).LocalObjectBoundsMax.xyz - GetPrimitiveData(Parameters).LocalObjectBoundsMin.xyz) / 400.0f;");
		return Custom;
	});

	struct FMaterialCase
	{
		const TCHAR* Name;
		TStrongObjectPtr<UMaterial> Material;
	};

	// Every material reads local bounds and nothing else from the mesh
	const FMaterialCase MaterialCases[] =
	{
		{ TEXT("object local bounds"), CreateBoundsExtentsMaterial<UMaterialExpressionObjectLocalBounds>() },
		{ TEXT("instance local bounds"), CreateBoundsExtentsMaterial<UMaterialExpressionBounds>() },
		{ TEXT("pre-skinned local bounds"), CreateBoundsExtentsMaterial<UMaterialExpressionPreSkinnedLocalBounds>() },
		{ TEXT("custom expression"), CustomExpressionMaterial },
	};

	// The cube is 100 units wide whatever the scale of its component
	const FLinearColor ExpectedColor(0.25f, 0.25f, 0.25f);

	for (const FMaterialCase& MaterialCase : MaterialCases)
	{
		for (const FUVLayoutCase& UVLayoutCase : UVLayoutCases)
		{
			const TStrongObjectPtr<UStaticMeshComponent> Components[] = { CreateCubeComponent(MakeTransform(TransformCases[1]), MaterialCase.Material.Get()) };

			TArray<FSurfaceSample> Samples;
			if (MergeAndSample(*this, Components, UVLayoutCase, Samples))
			{
				for (const FSurfaceSample& Sample : Samples)
				{
					TestSample(*this, MakeCaseName(UVLayoutCase, MaterialCase.Name), Sample, ExpectedColor);
				}
			}
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMeshMergeMaterialBakingObjectDataTest,
	"MeshMerge.MaterialBaking.ObjectData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FMeshMergeMaterialBakingObjectDataTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshMergeUtilities::Tests;

	// Two instances of the same mesh and material, which only differ by how they are placed in the world
	const FTransform NearTransform(FVector(0.0, 0.0, 0.0));
	const FTransform FarTransform(FRotator(0.0, 0.0, 90.0), FVector(1000.0, 0.0, 0.0), FVector(2.0));

	struct FObjectDataCase
	{
		const TCHAR* Name;
		TStrongObjectPtr<UMaterial> Material;
		FLinearColor ExpectedNearColor;
		FLinearColor ExpectedFarColor;
	};

	const FObjectDataCase ObjectDataCases[] =
	{
		{
			// (Object Position + 500) / 2000
			TEXT("object position"),
			CreateBaseColorMaterial([](UMaterial* InMaterial)
			{
				UMaterialExpressionAdd* Add = AddExpression<UMaterialExpressionAdd>(InMaterial);
				Add->A.Connect(0, AddExpression<UMaterialExpressionObjectPositionWS>(InMaterial));
				Add->ConstB = 500.0f;

				UMaterialExpressionDivide* Divide = AddExpression<UMaterialExpressionDivide>(InMaterial);
				Divide->A.Connect(0, Add);
				Divide->ConstB = 2000.0f;
				return Divide;
			}),
			FLinearColor(0.25f, 0.25f, 0.25f),
			FLinearColor(0.75f, 0.25f, 0.25f)
		},
		{
			// Object Radius / 400. The cube's bounding sphere has a radius of 50 * sqrt(3), times the scale of its component.
			TEXT("object radius"),
			CreateBaseColorMaterial([](UMaterial* InMaterial)
			{
				UMaterialExpressionDivide* Divide = AddExpression<UMaterialExpressionDivide>(InMaterial);
				Divide->A.Connect(0, AddExpression<UMaterialExpressionObjectRadius>(InMaterial));
				Divide->ConstB = 400.0f;
				return Divide;
			}),
			FLinearColor(0.2165f, 0.2165f, 0.2165f),
			FLinearColor(0.433f, 0.433f, 0.433f)
		},
		{
			// Object Bounds / 400. The cube's bounding box extends 50 units from its center, times the scale of its component.
			TEXT("object bounds"),
			CreateBaseColorMaterial([](UMaterial* InMaterial)
			{
				UMaterialExpressionDivide* Divide = AddExpression<UMaterialExpressionDivide>(InMaterial);
				Divide->A.Connect(0, AddExpression<UMaterialExpressionObjectBounds>(InMaterial));
				Divide->ConstB = 400.0f;
				return Divide;
			}),
			FLinearColor(0.125f, 0.125f, 0.125f),
			FLinearColor(0.25f, 0.25f, 0.25f)
		},
		{
			// The object orientation is the up axis of the component
			TEXT("object orientation"),
			CreateBaseColorMaterial([](UMaterial* InMaterial)
			{
				return AddUnitVectorToColor(InMaterial, AddExpression<UMaterialExpressionObjectOrientation>(InMaterial));
			}),
			UnitVectorToColor(NearTransform.GetUnitAxis(EAxis::Z)),
			UnitVectorToColor(FarTransform.GetUnitAxis(EAxis::Z))
		},
	};

	for (const FObjectDataCase& ObjectDataCase : ObjectDataCases)
	{
		for (const FUVLayoutCase& UVLayoutCase : UVLayoutCases)
		{
			const TStrongObjectPtr<UStaticMeshComponent> Components[] =
			{
				CreateCubeComponent(NearTransform, ObjectDataCase.Material.Get()),
				CreateCubeComponent(FarTransform, ObjectDataCase.Material.Get()),
			};

			TArray<FSurfaceSample> Samples;
			if (MergeAndSample(*this, Components, UVLayoutCase, Samples))
			{
				for (const FSurfaceSample& Sample : Samples)
				{
					const bool bIsNearInstance = Sample.Position.X < 500.0;
					const FString CaseName = FString::Printf(TEXT("%s, %s, %s"), ObjectDataCase.Name, bIsNearInstance ? TEXT("near instance") : TEXT("far instance"), UVLayoutCase.Name);
					TestSample(*this, CaseName, Sample, bIsNearInstance ? ObjectDataCase.ExpectedNearColor : ObjectDataCase.ExpectedFarColor);
				}
			}
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
