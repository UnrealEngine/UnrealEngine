// Copyright Epic Games, Inc. All Rights Reserved.

#include "DataflowRendering/DataflowRenderableTypeUtils.h"
#include "DataflowRendering/DataflowRenderableComponents.h"
#include "DataflowRendering/DataflowRenderableTypeInstance.h"
#include "Dataflow/DataflowEngineUtil.h"

#include "Components/DynamicMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"

#include "GeometryCollection/Facades/CollectionMeshFacade.h"
#include "GeometryCollection/GeometryCollectionUtility.h"
#include "GeometryCollection/GeometryCollectionAlgo.h"
#include "GeometryCollection/ManagedArrayCollection.h"

#include "DynamicMeshToMeshDescription.h"
#include "MeshDescriptionUVsToDynamicMesh.h"
#include "StaticMeshAttributes.h"

#include "Dataflow/DataflowEditorStyle.h"

FDataflowColorCommonRenderSettings::FDataflowColorCommonRenderSettings()
{
	constexpr bool bOnlyRGB = true;
	ColorRamp.SetColorAtTime(0.0f, FLinearColor::Red, bOnlyRGB);
	ColorRamp.SetColorAtTime(0.25f, FLinearColor::Yellow, bOnlyRGB);
	ColorRamp.SetColorAtTime(0.5f, FLinearColor::Green, bOnlyRGB);
	ColorRamp.SetColorAtTime(0.75f, FLinearColor(FColor::Purple), bOnlyRGB);
	ColorRamp.SetColorAtTime(1.0f, FLinearColor::Blue, bOnlyRGB);
}

namespace UE::Dataflow::Rendering
{
	namespace Private
	{
		constexpr float UvScaleFactor = 100.f;

		FVector3d ConvertUvToPosition(const FVector2f& Uv)
		{
			return FVector3d((1 - Uv.Y) * UvScaleFactor, (Uv.X * UvScaleFactor), 0);
		}
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	UMaterial* GetVertexMaterial()
	{
		return FDataflowEditorStyle::Get().VertexMaterial;
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	TSharedPtr<UE::Geometry::FDynamicMesh3> GenerateUvMesh(const FMeshDescription& MeshDescription, int32 UvChannel)
	{
		if (UvChannel < MeshDescription.GetNumUVElementChannels())
		{
			UE::Geometry::FMeshDescriptionUVsToDynamicMesh Converter;
			Converter.UVLayerIndex = UvChannel;
			Converter.ScaleFactor = Private::UvScaleFactor;
			return Converter.GetUVMesh(&MeshDescription);
		}
		return {};
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	TSharedPtr<UE::Geometry::FDynamicMesh3> GenerateUvMesh(const UStaticMesh& StaticMesh, int32 UvChannel)
	{
		if (const FMeshDescription* MeshDescription = StaticMesh.GetMeshDescription(0))
		{
			return GenerateUvMesh(*MeshDescription, UvChannel);
		}
		return {};
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	TSharedPtr<UE::Geometry::FDynamicMesh3> GenerateUvMesh(const USkeletalMesh& SkeletalMesh, int32 UvChannel)
	{
		if (const FMeshDescription* MeshDescription = SkeletalMesh.GetMeshDescription(0))
		{
			return GenerateUvMesh(*MeshDescription, UvChannel);
		}
		return {};
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	TSharedPtr<UE::Geometry::FDynamicMesh3> GenerateUvMesh(const UE::Geometry::FDynamicMesh3& DynamicMesh, int32 UvChannel)
	{
		// first create  mesh description for this dynamic mesh
		FMeshDescription MeshDescription;
		{
			FStaticMeshAttributes Attributes(MeshDescription);
			Attributes.Register();
			FConversionToMeshDescriptionOptions ConverterOptions;
			FDynamicMeshToMeshDescription Converter(ConverterOptions);
			Converter.Convert(&DynamicMesh, MeshDescription);
		}

		// generate the UV mesh from it 
		return GenerateUvMesh(MeshDescription, UvChannel);
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	TSharedPtr<UE::Geometry::FDynamicMesh3> GenerateUvMesh(const FManagedArrayCollection& Collection, int32 UvChannel)
	{
		const GeometryCollection::Facades::FCollectionUVFacade UVFacade(Collection);
		const GeometryCollection::Facades::FCollectionMeshFacade MeshFacade(Collection);
		if (!UVFacade.IsValid() || !MeshFacade.IndicesAttribute.IsValid())
		{
			return {};
		}

		if (!UVFacade.FindUVLayer(UvChannel))
		{
			return {};
		}

		TSharedPtr<FDynamicMesh3> MeshOut = MakeShared<FDynamicMesh3>();

		// create vertices from Uvs
		MeshOut->BeginUnsafeVerticesInsert();
		const TManagedArray<FVector2f>& UVs = UVFacade.GetUVLayer(UvChannel);
		for (int32 UvIndex = 0; UvIndex < UVs.Num(); ++UvIndex)
		{
			MeshOut->InsertVertex(UvIndex, Private::ConvertUvToPosition(UVs[UvIndex]), true);
		}
		MeshOut->EndUnsafeVerticesInsert();

		// connect them using the regular triangles
		MeshOut->BeginUnsafeTrianglesInsert();
		for (int32 TriIndex = 0; TriIndex < MeshFacade.IndicesAttribute.Num(); ++TriIndex)
		{
			const bool bIsVisible = (MeshFacade.VisibleAttribute.IsValid()) ? MeshFacade.VisibleAttribute.Get()[TriIndex] : true;
			if (bIsVisible)
			{
				const FIntVector& Triangle = MeshFacade.IndicesAttribute[TriIndex];
				MeshOut->InsertTriangle(TriIndex, { Triangle.X, Triangle.Y, Triangle.Z }, 0, true);
			}
		}
		MeshOut->EndUnsafeTrianglesInsert();

		return MeshOut;
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	void SetUvMaterial(UDynamicMeshComponent& Component, int32 MaterialIndex)
	{
		UMaterialInterface* UvMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/UVEditor/Materials/UVEditor_UnwrapMaterial"));
		Component.SetMaterial(MaterialIndex, UvMaterial);
		Component.SetTwoSided(true); // need to be two sided for the Uv display
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////
	
	UDynamicMeshComponent* AddDynamicMeshComponent(UE::Geometry::FDynamicMesh3&& DynamicMesh, FRenderableComponents& OutComponents)
	{
		if (UDynamicMeshComponent* Component = OutComponents.AddNewComponent<UDynamicMeshComponent>())
		{
			Component->SetMesh(MoveTemp(DynamicMesh));
			return Component;
		}
		return nullptr;
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////
	
	int32 GetUVChannelFromInstance(const FRenderableTypeInstance& Instance, int32 DefaultValue)
	{
		const static FName DataflowUVChannelName(TEXT("DataflowUVChannel"));
		return Instance.GetOutputValueByType<int32>(DefaultValue, DataflowUVChannelName);
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	FLinearColor GetColor(const int32 InIdx, const FBox& InComponentBoundingBox, const FVector& InCenter, float InSize,
		const FDataflowColorCommonRenderSettings& InSettings)
	{
		FLinearColor Color = FLinearColor::White;

		if (InSettings.ColorMethod == EDataflowColorMethodType::Constant)
		{
			Color = InSettings.Color;
		}
		else if (InSettings.ColorMethod == EDataflowColorMethodType::Random)
		{
			Color = UE::Dataflow::Color::GetRandomColor(InSettings.RandomSeed, InIdx);
		}
		else if (InSettings.ColorMethod == EDataflowColorMethodType::BySize)
		{
			if (InSize < InSettings.SizeMin)
			{
				InSize = InSettings.SizeMin;
			}
			else if (InSize > InSettings.SizeMax)
			{
				InSize = InSettings.SizeMax;
			}

			if (InSettings.SizeMax - InSettings.SizeMin > UE_SMALL_NUMBER)
			{
				float NormSize = (InSize - InSettings.SizeMin) / (InSettings.SizeMax - InSettings.SizeMin);

				Color = InSettings.ColorRamp.GetLinearColorValue(NormSize);
			}
		}
		else if (InSettings.ColorMethod == EDataflowColorMethodType::BoundingBox)
		{
			if (InComponentBoundingBox.GetExtent().X > UE_SMALL_NUMBER &&
				InComponentBoundingBox.GetExtent().Y > UE_SMALL_NUMBER &&
				InComponentBoundingBox.GetExtent().Z > UE_SMALL_NUMBER)
			{
				float DeltaX = (InCenter.X - InComponentBoundingBox.Min.X) / (InComponentBoundingBox.Max.X - InComponentBoundingBox.Min.X);
				float DeltaY = (InCenter.Y - InComponentBoundingBox.Min.Y) / (InComponentBoundingBox.Max.Y - InComponentBoundingBox.Min.Y);
				float DeltaZ = (InCenter.Z - InComponentBoundingBox.Min.Z) / (InComponentBoundingBox.Max.Z - InComponentBoundingBox.Min.Z);

				switch (InSettings.PermutationIndex)
				{
				case 0:
					Color = FLinearColor(DeltaX, DeltaY, DeltaZ);
					break;
				case 1:
					Color = FLinearColor(DeltaX, 1.f - DeltaY, DeltaZ);
					break;
				case 2:
					Color = FLinearColor(DeltaX, DeltaY, 1.f - DeltaZ);
					break;
				case 3:
					Color = FLinearColor(DeltaX, 1.f - DeltaY, 1.f - DeltaZ);
					break;
				case 4:
					Color = FLinearColor(DeltaX, DeltaZ, DeltaY);
					break;
				case 5:
					Color = FLinearColor(DeltaX, 1.f - DeltaZ, DeltaY);
					break;
				case 6:
					Color = FLinearColor(DeltaX, DeltaZ, 1.f - DeltaY);
					break;
				case 7:
					Color = FLinearColor(DeltaX, 1.f - DeltaZ, 1.f - DeltaY);
					break;
				case 8:
					Color = FLinearColor(DeltaY, DeltaX, DeltaZ);
					break;
				case 9:
					Color = FLinearColor(DeltaY, 1.f - DeltaX, DeltaZ);
					break;
				case 10:
					Color = FLinearColor(DeltaY, DeltaX, 1.f - DeltaZ);
					break;
				case 11:
					Color = FLinearColor(DeltaY, 1.f - DeltaX, 1.f - DeltaZ);
					break;
				case 12:
					Color = FLinearColor(DeltaY, DeltaZ, DeltaX);
					break;
				case 13:
					Color = FLinearColor(DeltaY, 1.f - DeltaZ, DeltaX);
					break;
				case 14:
					Color = FLinearColor(DeltaY, DeltaZ, 1.f - DeltaX);
					break;
				case 15:
					Color = FLinearColor(DeltaY, 1.f - DeltaZ, 1.f - DeltaX);
					break;
				case 16:
					Color = FLinearColor(DeltaZ, DeltaX, DeltaY);
					break;
				case 17:
					Color = FLinearColor(DeltaZ, 1.f - DeltaX, DeltaY);
					break;
				case 18:
					Color = FLinearColor(DeltaZ, DeltaX, 1.f - DeltaY);
					break;
				case 19:
					Color = FLinearColor(DeltaZ, 1.f - DeltaX, 1.f - DeltaY);
					break;
				case 20:
					Color = FLinearColor(DeltaZ, DeltaY, DeltaX);
					break;
				case 21:
					Color = FLinearColor(DeltaZ, 1.f - DeltaY, DeltaX);
					break;
				case 22:
					Color = FLinearColor(DeltaZ, DeltaY, 1.f - DeltaX);
					break;
				case 23:
					Color = FLinearColor(DeltaZ, 1.f - DeltaY, 1.f - DeltaX);
					break;
				default:
					Color = FLinearColor(DeltaX, DeltaY, DeltaZ);
					break;
				}
			}
		}

		return Color;
	}
}
