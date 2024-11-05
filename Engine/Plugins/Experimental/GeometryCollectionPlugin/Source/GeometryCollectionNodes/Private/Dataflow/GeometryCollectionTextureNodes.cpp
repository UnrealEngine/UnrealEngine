// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/GeometryCollectionTextureNodes.h"
#include "GeometryCollection/GeometryCollectionObject.h"

namespace UE::Dataflow
{
	void RegisterGeometryCollectionTextureNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FBakeTextureFromCollectionDataflowNode);

		static const FLinearColor CDefaultNodeBodyTintColor = FLinearColor(0.f, 0.f, 0.f, 0.5f);
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("GeometryCollection|Texture", FLinearColor(.1f, 1.f, 0.6f), CDefaultNodeBodyTintColor);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////

FBakeTextureFromCollectionDataflowNode::FBakeTextureFromCollectionDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&FaceSelection);
	RegisterInputConnection(&UVChannel);
	RegisterInputConnection(&GutterSize);
	RegisterInputConnection(&Resolution);

	RegisterOutputConnection(&Collection, &Collection);
	RegisterOutputConnection(&Image);
}

void FBakeTextureFromCollectionDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Collection))
	{
		SafeForwardInput(Context, &Collection, &Collection);
	}
	else if (Out->IsA(&Image))
	{
		FManagedArrayCollection InCollection = GetValue(Context, &Collection);
		const int32 InUVChannel = GetValue(Context, &UVChannel);
		const int32 InResolution = (int32)GetValue(Context, &Resolution);
		const int32 InGutterSize = GetValue(Context, &GutterSize);

		TUniquePtr<FGeometryCollection> GeomCollection = TUniquePtr<FGeometryCollection>(InCollection.NewCopy<FGeometryCollection>());
		check(GeomCollection.IsValid());

		const UE::Geometry::FIndex4i BakeAttributes{ (int32)RedChannel, (int32)GreenChannel, (int32)BlueChannel, (int32)AlphaChannel };

		UE::PlanarCut::FTextureAttributeSettings BakeAttributeSettings;
		BakeAttributeSettings.ToExternal_MaxDistance = MaxDistance;
		BakeAttributeSettings.AO_Rays = OcclusionRays;
		BakeAttributeSettings.AO_BlurRadius = OcclusionBlurRadius;
		BakeAttributeSettings.Curvature_BlurRadius = CurvatureBlurRadius;
		BakeAttributeSettings.Curvature_SmoothingSteps = SmoothingIterations;
		BakeAttributeSettings.Curvature_VoxelRes = VoxelResolution;
		BakeAttributeSettings.Curvature_ThicknessFactor = ThicknessFactor;
		BakeAttributeSettings.Curvature_MaxValue = MaxCurvature;
		BakeAttributeSettings.ClearGutterChannel = 3; // default clear the gutters for the alpha channel, so it shows more clearly the island boundaries

		UE::Geometry::TImageBuilder<FVector4f> ImageBuilder;
		ImageBuilder.SetDimensions({ InResolution, InResolution });
		ImageBuilder.Clear(FVector4f(1, 0, 0, 0));

		if (IsConnected(&FaceSelection))
		{
			const FDataflowFaceSelection& InFaceSelection = GetValue(Context, &FaceSelection);
			if (InFaceSelection.Num() > 0)
			{
				TArray<bool> FacesToBake;
				FacesToBake.SetNumUninitialized(InFaceSelection.Num());
				for (int32 Index = 0; Index < InFaceSelection.Num(); ++Index)
				{
					FacesToBake[Index] = InFaceSelection.IsSelected(Index);
				}

				UE::PlanarCut::TextureSpecifiedFaces(
					InUVChannel, *GeomCollection, InGutterSize,
					BakeAttributes, BakeAttributeSettings, ImageBuilder,
					FacesToBake, nullptr /* Progress */);
			}
		}
		else
		{
			// selection not connected, bake all faces
			UE::PlanarCut::TextureSpecifiedFaces(
				InUVChannel, *GeomCollection, InGutterSize,
				BakeAttributes, BakeAttributeSettings, ImageBuilder,
				UE::PlanarCut::ETargetFaces::AllFaces, {}, nullptr /* Progress */);
		}

		// copy the image data over and set the corresponding value
		FDataflowImage OutImage;
		OutImage.CreateRGBA32F(InResolution, InResolution);
		OutImage.CopyRGBAPixels(ImageBuilder.GetImageBuffer());
		SetValue(Context, MoveTemp(OutImage), &Image);
	}
}

