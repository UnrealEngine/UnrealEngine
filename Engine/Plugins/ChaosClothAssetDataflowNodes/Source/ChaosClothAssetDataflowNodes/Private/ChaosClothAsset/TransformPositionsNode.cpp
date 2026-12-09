// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/TransformPositionsNode.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Dataflow/DataflowInputOutput.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TransformPositionsNode)

#define LOCTEXT_NAMESPACE "ChaosClothAssetTransformPositionsNode"

FChaosClothAssetTransformPositionsNode::FChaosClothAssetTransformPositionsNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
	auto RegisterHiddenInput = [this](const auto* Reference)
		{
			RegisterInputConnection(Reference)
				.SetCanHidePin(true)
				.SetPinIsHidden(true);
		};
	RegisterHiddenInput(&Sim2DScale);
	RegisterHiddenInput(&Sim2DRotation);
	RegisterHiddenInput(&Sim2DTranslation);
	RegisterHiddenInput(&Sim3DScale);
	RegisterHiddenInput(&Sim3DRotation);
	RegisterHiddenInput(&Sim3DTranslation);
	RegisterHiddenInput(&RenderScale);
	RegisterHiddenInput(&RenderRotation);
	RegisterHiddenInput(&RenderTranslation);
}

void FChaosClothAssetTransformPositionsNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		using namespace UE::Chaos::ClothAsset;

		// Evaluate in collection
		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));

		// Always check for a valid cloth collection/facade to avoid processing non cloth collections
		FCollectionClothFacade ClothFacade(ClothCollection);
		if (ClothFacade.IsValid())
		{
			if (bTransform2DSimPositions)
			{
				const FVector2f Scale = GetValue(Context, &Sim2DScale);
				const float Rotation = GetValue(Context, &Sim2DRotation);
				const FVector2f Translation = GetValue(Context, &Sim2DTranslation);
				auto Transform2D = [&Scale, Rotation, &Translation](TArrayView<FVector2f>&& SimPositions2D)
				{
					for (FVector2f& SimPosition : SimPositions2D)
					{
						// Scale
						SimPosition = SimPosition * Scale;
						// Rotate
						float SinAngle, CosAngle;
						FMath::SinCos(&SinAngle, &CosAngle, FMath::DegreesToRadians(Rotation));
						SimPosition = FVector2f(
							SimPosition.X * CosAngle - SimPosition.Y * SinAngle,
							SimPosition.Y * CosAngle + SimPosition.X * SinAngle);  // Clockwise rotation
						// Translate
						SimPosition += Translation;
					}
				};

				if (Sim2DPattern == INDEX_NONE)
				{
					Transform2D(ClothFacade.GetSimPosition2D());
				}
				else
				{
					const int32 NumPatterns = ClothFacade.GetNumSimPatterns();
					if (Sim2DPattern >= 0 && Sim2DPattern < NumPatterns)
					{
						FCollectionClothSimPatternFacade ClothPatternFacade = ClothFacade.GetSimPattern(Sim2DPattern);
						Transform2D(ClothPatternFacade.GetSimPosition2D());
					}
				}
			}
			if (bTransform3DSimPositions)
			{
				const FVector3f Scale = GetValue(Context, &Sim3DScale);
				const FVector3f Rotation = GetValue(Context, &Sim3DRotation);
				const FVector3f Translation = GetValue(Context, &Sim3DTranslation);
				const FTransform3f Transform(FRotator3f(Rotation.X, Rotation.Y, Rotation.Z), Translation, Scale);

				TArrayView<FVector3f> SimPositions3D = ClothFacade.GetSimPosition3D();
				for (FVector3f& SimPosition : SimPositions3D)
				{
					SimPosition = Transform.TransformPosition(SimPosition);
				}
			}
			if (bTransformRenderPositions)
			{
				const FVector3f Scale = GetValue(Context, &RenderScale);
				const FVector3f Rotation = GetValue(Context, &RenderRotation);
				const FVector3f Translation = GetValue(Context, &RenderTranslation);
				const FTransform3f Transform(FRotator3f(Rotation.X, Rotation.Y, Rotation.Z), Translation, Scale);
				auto Transform3D = [&Transform](TArrayView<FVector3f>&& RenderPositions)
				{
					for (FVector3f& RenderPosition : RenderPositions)
					{
						RenderPosition = Transform.TransformPosition(RenderPosition);
					}
				};

				if (RenderPattern == INDEX_NONE)
				{
					Transform3D(ClothFacade.GetRenderPosition());
				}
				else
				{
					const int32 NumPatterns = ClothFacade.GetNumRenderPatterns();
					if (RenderPattern >= 0 && RenderPattern < NumPatterns)
					{
						FCollectionClothRenderPatternFacade RenderPatternFacade = ClothFacade.GetRenderPattern(RenderPattern);
						Transform3D(RenderPatternFacade.GetRenderPosition());
					}
				}
			}
		}

		SetValue(Context, MoveTemp(*ClothCollection), &Collection);
	}
}

#undef LOCTEXT_NAMESPACE
