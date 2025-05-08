// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/GeometryCollectionUtils.h"

namespace UE::Dataflow
{
	namespace Utils
	{
#if WITH_EDITOR
		void DebugDrawProximity(IDataflowDebugDrawInterface& DataflowRenderingInterface,
			const FManagedArrayCollection& Collection,
			const FLinearColor Color,
			const float LineWidthMultiplier,
			const float CenterSize,
			const FLinearColor CenterColor,
			const bool bRandomizeColor,
			const int32 ColorRandomSeed)
		{
			DataflowRenderingInterface.SetLineWidth(LineWidthMultiplier);
			DataflowRenderingInterface.SetWireframe(true);
			DataflowRenderingInterface.SetWorldPriority();
			DataflowRenderingInterface.SetPointSize(CenterSize);

			if (Collection.HasAttribute("Proximity", FGeometryCollection::GeometryGroup) &&
				Collection.HasAttribute("BoundingBox", FGeometryCollection::GeometryGroup))
			{
				const TManagedArray<TSet<int32>>& Proximity = Collection.GetAttribute<TSet<int32>>("Proximity", FGeometryCollection::GeometryGroup);
				const TManagedArray<FBox>& BoundingBox = Collection.GetAttribute<FBox>("BoundingBox", FGeometryCollection::GeometryGroup);

				const int32 NumGeometry = Collection.NumElements(FGeometryCollection::GeometryGroup);
				TArray<FVector> Centers;
				for (int32 Idx = 0; Idx < NumGeometry; ++Idx)
				{
					if (Proximity[Idx].Num() > 0)
					{
						const FVector Center = BoundingBox[Idx].GetCenter();

						Centers.Add(Center);

						if (bRandomizeColor)
						{
							DataflowRenderingInterface.SetColor(UE::Dataflow::Color::GetRandomColor(ColorRandomSeed + 17, Idx));
						}
						else
						{
							DataflowRenderingInterface.SetColor(Color);
						}

						for (int32 IdxOther : Proximity[Idx])
						{
							const FVector CenterOther = BoundingBox[IdxOther].GetCenter();

							DataflowRenderingInterface.DrawLine(Center, CenterOther);
						}

						DataflowRenderingInterface.SetPointSize(CenterSize);
						DataflowRenderingInterface.SetColor(CenterColor);
						for (FVector& Point : Centers)
						{
							DataflowRenderingInterface.DrawPoint(Point);
						}

						Centers.Empty();
					}
				}
			}
		}
#endif
	}
}
