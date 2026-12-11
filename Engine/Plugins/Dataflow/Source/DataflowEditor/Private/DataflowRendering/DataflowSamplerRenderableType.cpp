// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowRendering/DataflowSamplerRenderableType.h"

#include "Drawing/PointSetComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Drawing/LineSetComponent.h"
#include "Components/BoxComponent.h"

#include "Dataflow/DataflowRenderingViewMode.h"

#include "DataflowRendering/DataflowRenderableComponents.h"
#include "DataflowRendering/DataflowRenderableType.h"
#include "DataflowRendering/DataflowRenderableTypeInstance.h"
#include "DataflowRendering/DataflowRenderableTypeRegistry.h"
#include "DataflowRendering/DataflowRenderableTypeUtils.h"
#include "Dataflow/DataflowEngineUtil.h"
#include "Curves/ColorRampPresets.h"

#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"

#include "GeometryCollection/Facades/PointsFacade.h"
#include "Dataflow/DataflowPoints.h"
#include "Dataflow/DataflowUtils.h"

#include "UObject/ObjectPtr.h"
#include "Dataflow/SamplerNodes/DataflowSamplerTypes.h"
#include "Generators/RectangleMeshGenerator.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/MeshNormals.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMeshEditor.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshTransforms.h"

FDataflowSamplerColorSettings::FDataflowSamplerColorSettings()
{
	UE::ColorRampPresets::ApplyBuiltInPreset(UE::ColorRampPresets::Names::HueSpectrum, ColorRamp);
}

void UDataflowFloatSamplerRenderSettings::UpdateVisibility()
{
	bool bIs2D = DisplayType == EDataflowSamplerRenderSettingsSamplerDisplayType::DisplayType_2D;

	Settings2D.Points.bVisible = bIs2D;
	Settings2D.Slice.bVisible = bIs2D;
	Settings2D.Color.bVisible = bIs2D;

	Settings3D.Points3D.bVisible = !bIs2D;
	Settings3D.Slice3D.bVisible = !bIs2D;
	Settings3D.Range.bVisible = !bIs2D;
	Settings3D.Bounds.bVisible = !bIs2D;
	Settings3D.Color3D.bVisible = !bIs2D;

	Settings3D.Slice3D.bVisible = (Settings3D.DisplayType == EDataflowSamplerRenderSettings3DDisplay::Slicing && !bIs2D);
	Settings3D.Range.bVisible = (Settings3D.DisplayType == EDataflowSamplerRenderSettings3DDisplay::Range && !bIs2D);
	Settings3D.Bounds.bVisible = (Settings3D.DisplayType == EDataflowSamplerRenderSettings3DDisplay::Bounds && !bIs2D);
}

UDataflowFloatSamplerRenderSettings::UDataflowFloatSamplerRenderSettings(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	UpdateVisibility();
}

void UDataflowFloatSamplerRenderSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UDataflowFloatSamplerRenderSettings, DisplayType))
	{
		UpdateVisibility();
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

namespace UE::Dataflow::Private
{
	class FFloatSamplerSurfaceRenderableType : public IRenderableType
	{
		UE_DATAFLOW_IRENDERABLE_PRIMARY_TYPE(FDataflowFloatSampler, Sampler);
		UE_DATAFLOW_IRENDERABLE_RENDER_GROUP(Sampler);
		UE_DATAFLOW_IRENDERABLE_VIEW_MODE(FDataflowConstruction3DViewMode);
		UE_DATAFLOW_IRENDERABLE_SETTINGS(UDataflowFloatSamplerRenderSettings);

	public:
		FFloatSamplerSurfaceRenderableType()
		{
			Material = UE::Dataflow::RenderMaterial::GetDataflowPointsMaterial();
		}

		virtual void GetPrimitiveComponents(const FRenderableTypeInstance& Instance, FRenderableComponents& OutComponents) const override
		{
			static FName BaseParentName = TEXT("FloatSampler");
			UPrimitiveComponent* ParentComponent = OutComponents.AddNewComponent<UStaticMeshComponent>(BaseParentName);
			if (!ParentComponent)
			{
				return;
			}

			const UDataflowFloatSamplerRenderSettings* Settings = Instance.GetTypedRenderSettings<UDataflowFloatSamplerRenderSettings>();
			if (Settings && Settings->bRender)
			{
				const FDataflowFloatSampler& InSampler = GetSampler(Instance);

				FBox RenderBounds = InSampler.GetRenderBounds();
				if (Settings->RenderBounds.bOverrideBounds)
				{
					RenderBounds.Min = Settings->RenderBounds.Center - Settings->RenderBounds.Extent;
					RenderBounds.Max = Settings->RenderBounds.Center + Settings->RenderBounds.Extent;
				}

				auto GetColorForNormalizedValue = [&](const float Value, const float Min, const float Max, const FLinearColorRamp& ColorRamp) -> FColor
				{
					if (Max - Min > UE_SMALL_NUMBER)
					{
						const float ValueClamped = FMath::Clamp(Value, Min, Max);
						const float NormalizedValue = (ValueClamped - Min) / (Max - Min);

						FLinearColor Color = ColorRamp.GetLinearColorValue(NormalizedValue);
						return Color.ToFColor(true).WithAlpha(255);
					}
					else
					{
						return FColor::Green;
					}
				};

				EDataflowSamplerRenderSettingsSlicePlane Plane = InSampler.GetRenderPlane();

				TArray<FVector> Points;
				int32 NumPoints;

				const FName PointComponentName = Instance.GetComponentName(TEXT("FloatSampler"));

				TArray<FRenderablePoint> RenderablePoints;

				FDataflowPoints DataflowPoints;
				GeometryCollection::Facades::FPointsFacade PointsFacade = DataflowPoints.GetPointsFacade();

				if (Settings->DisplayType == EDataflowSamplerRenderSettingsSamplerDisplayType::DisplayType_2D)
				{
					if (Settings->Settings2D.Slice.bOverridePlane)
					{
						Plane = Settings->Settings2D.Slice.Plane;
					}

					if (PointsFacade.GeneratePointsOnPlane(RenderBounds, uint8(Plane),
						Settings->Settings2D.Points.PointSeparation, Settings->Settings2D.Slice.Offset))
					{
						NumPoints = PointsFacade.GetNumPoints();
						if (NumPoints > 0)
						{
							Points = PointsFacade.GetPointsAsArray();

							TArray<float> Values;
							Values.SetNumUninitialized(NumPoints);

							InSampler.Sample(TArray<FVector3f>(Points), Values);

							RenderablePoints.Reserve(NumPoints);

							for (int32 Idx = 0; Idx < NumPoints; ++Idx)
							{
								const FColor Color = GetColorForNormalizedValue(Values[Idx], Settings->Settings2D.Color.Min, Settings->Settings2D.Color.Max, Settings->Settings2D.Color.ColorRamp);
								RenderablePoints.Add(FRenderablePoint(Points[Idx], Color, Settings->Settings2D.Points.Size));
							}
						}
					}
				}
				else if (Settings->DisplayType == EDataflowSamplerRenderSettingsSamplerDisplayType::DisplayType_3D)
				{
					if (PointsFacade.GeneratePointsInBox(RenderBounds, Settings->Settings3D.Points3D.PointSeparation))
					{
						if (Settings->Settings3D.Slice3D.bOverridePlane)
						{
							Plane = Settings->Settings3D.Slice3D.Plane;
						}

						NumPoints = PointsFacade.GetNumPoints();
						if (NumPoints > 0)
						{
							Points = PointsFacade.GetPointsAsArray();

							TArray<float> Values; Values.SetNumUninitialized(NumPoints);
							InSampler.Sample(TArray<FVector3f>(Points), Values);

							RenderablePoints.Reserve(NumPoints);

							TArray<FColor> ColorArr;
							ColorArr.Reserve(NumPoints);

							for (int32 Idx = 0; Idx < NumPoints; ++Idx)
							{
								const FColor Color = GetColorForNormalizedValue(Values[Idx], Settings->Settings3D.Color3D.Min, Settings->Settings3D.Color3D.Max, Settings->Settings3D.Color3D.ColorRamp);
								ColorArr.Add(Color);
							}

							if (Settings->Settings3D.DisplayType == EDataflowSamplerRenderSettings3DDisplay::Slicing)
							{
								for (int32 Idx = 0; Idx < NumPoints; ++Idx)
								{
									if (Plane == EDataflowSamplerRenderSettingsSlicePlane::XYPlane)
									{
										float Z = RenderBounds.GetCenter().Z + Settings->Settings3D.Slice3D.Offset * RenderBounds.GetExtent().Z;

										if (Points[Idx].Z >= Z)
										{
											RenderablePoints.Add(FRenderablePoint(Points[Idx], ColorArr[Idx], Settings->Settings3D.Points3D.Size));
										}
									}
									else if (Plane == EDataflowSamplerRenderSettingsSlicePlane::YZPlane)
									{
										float X = RenderBounds.GetCenter().X + Settings->Settings3D.Slice3D.Offset * RenderBounds.GetExtent().X;

										if (Points[Idx].X >= X)
										{
											RenderablePoints.Add(FRenderablePoint(Points[Idx], ColorArr[Idx], Settings->Settings3D.Points3D.Size));
										}
									}
									else if (Plane == EDataflowSamplerRenderSettingsSlicePlane::ZXPlane)
									{
										float Y = RenderBounds.GetCenter().Y + Settings->Settings3D.Slice3D.Offset * RenderBounds.GetExtent().Y;

										if (Points[Idx].Y >= Y)
										{
											RenderablePoints.Add(FRenderablePoint(Points[Idx], ColorArr[Idx], Settings->Settings3D.Points3D.Size));
										}
									}
								}
							}
							else if (Settings->Settings3D.DisplayType == EDataflowSamplerRenderSettings3DDisplay::Range)
							{
								for (int32 Idx = 0; Idx < NumPoints; ++Idx)
								{
									if ((Settings->Settings3D.Range.RangeOperation == EDataflowSamplerRenderSettings3DRangeOperation::Larger && Values[Idx] > Settings->Settings3D.Range.Threshold1) ||
										(Settings->Settings3D.Range.RangeOperation == EDataflowSamplerRenderSettings3DRangeOperation::Smaller && Values[Idx] < Settings->Settings3D.Range.Threshold1) ||
										(Settings->Settings3D.Range.RangeOperation == EDataflowSamplerRenderSettings3DRangeOperation::Equal && FMath::Abs(Values[Idx] - Settings->Settings3D.Range.Threshold1) < 0.01) ||
										(Settings->Settings3D.Range.RangeOperation == EDataflowSamplerRenderSettings3DRangeOperation::Between && (Values[Idx] > Settings->Settings3D.Range.Threshold1) && (Values[Idx] < Settings->Settings3D.Range.Threshold2)))
									{
										RenderablePoints.Add(FRenderablePoint(Points[Idx], ColorArr[Idx], Settings->Settings3D.Points3D.Size));
									}
								}
							}
							else if (Settings->Settings3D.DisplayType == EDataflowSamplerRenderSettings3DDisplay::Bounds)
							{
								if (Settings->Settings3D.Bounds.Bounds == EDataflowSamplerRenderSettingsBoundsMethod::Center)
								{
									const float MinValueX = RenderBounds.GetCenter().X - Settings->Settings3D.Bounds.BoundsOffset * RenderBounds.GetExtent().X;
									const float MaxValueX = RenderBounds.GetCenter().X + Settings->Settings3D.Bounds.BoundsOffset * RenderBounds.GetExtent().X;
									const float MinValueY = RenderBounds.GetCenter().Y - Settings->Settings3D.Bounds.BoundsOffset * RenderBounds.GetExtent().Y;
									const float MaxValueY = RenderBounds.GetCenter().Y + Settings->Settings3D.Bounds.BoundsOffset * RenderBounds.GetExtent().Y;
									const float MinValueZ = RenderBounds.GetCenter().Z - Settings->Settings3D.Bounds.BoundsOffset * RenderBounds.GetExtent().Z;
									const float MaxValueZ = RenderBounds.GetCenter().Z + Settings->Settings3D.Bounds.BoundsOffset * RenderBounds.GetExtent().Z;

									for (int32 Idx = 0; Idx < NumPoints; ++Idx)
									{
										if ((Points[Idx].X > MinValueX && Points[Idx].X < MaxValueX) &&
											(Points[Idx].Y > MinValueY && Points[Idx].Y < MaxValueY) &&
											(Points[Idx].Z > MinValueZ && Points[Idx].Z < MaxValueZ))
										{
											RenderablePoints.Add(FRenderablePoint(Points[Idx], ColorArr[Idx], Settings->Settings3D.Points3D.Size));
										}
									}
								}
								else if (Settings->Settings3D.Bounds.Bounds == EDataflowSamplerRenderSettingsBoundsMethod::Corner)
								{
									const float MinValueX = RenderBounds.Min.X;
									const float MaxValueX = RenderBounds.Min.X + 2.0 * Settings->Settings3D.Bounds.BoundsOffset * RenderBounds.GetExtent().X;
									const float MinValueY = RenderBounds.Min.Y;
									const float MaxValueY = RenderBounds.Min.Y + 2.0 * Settings->Settings3D.Bounds.BoundsOffset * RenderBounds.GetExtent().Y;
									const float MinValueZ = RenderBounds.Min.Z;
									const float MaxValueZ = RenderBounds.Min.Z + 2.0 * Settings->Settings3D.Bounds.BoundsOffset * RenderBounds.GetExtent().Z;

									for (int32 Idx = 0; Idx < NumPoints; ++Idx)
									{
										if ((Points[Idx].X > MinValueX && Points[Idx].X < MaxValueX) &&
											(Points[Idx].Y > MinValueY && Points[Idx].Y < MaxValueY) &&
											(Points[Idx].Z > MinValueZ && Points[Idx].Z < MaxValueZ))
										{
											RenderablePoints.Add(FRenderablePoint(Points[Idx], ColorArr[Idx], Settings->Settings3D.Points3D.Size));
										}
									}
								}
							}
						}
					}
				}

				// Render box					
				static const FName BoxComponentName = TEXT("RenderBounds");

				if (UBoxComponent* BoxComponent = OutComponents.AddNewComponent<UBoxComponent>(BoxComponentName, ParentComponent))
				{
					BoxComponent->SetBoxExtent(RenderBounds.GetExtent());
						
					FTransform Transform = FTransform::Identity;
					Transform.SetTranslation(RenderBounds.GetCenter());
						
					BoxComponent->SetWorldTransform(Transform);
				}

				// Render points
				if (UPointSetComponent* PointComponent = OutComponents.AddNewComponent<UPointSetComponent>(PointComponentName, ParentComponent))
				{
					PointComponent->ReservePoints(RenderablePoints.Num());
					PointComponent->AddPoints(RenderablePoints);

					PointComponent->SetPointMaterial(Material);
				}
			}
		}

		UMaterialInterface* Material = nullptr;
	};
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////

UDataflowVectorSamplerRenderSettings::UDataflowVectorSamplerRenderSettings(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	UpdateVisibility();
}

void UDataflowVectorSamplerRenderSettings::UpdateVisibility()
{
	bool bIs2D = DisplayType == EDataflowSamplerRenderSettingsSamplerDisplayType::DisplayType_2D;

	Settings2D.Points.bVisible = bIs2D;
	Settings2D.Slice.bVisible = bIs2D;
	Settings2D.Vectors.bVisible = bIs2D;
	Settings2D.Color.bVisible = bIs2D;

	Settings3D.Points.bVisible = !bIs2D;
	Settings3D.Slice3D.bVisible = !bIs2D;
	Settings3D.Vectors.bVisible = !bIs2D;
	Settings3D.Color3D.bVisible = !bIs2D;
}

void UDataflowVectorSamplerRenderSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UDataflowFloatSamplerRenderSettings, DisplayType))
	{
		UpdateVisibility();
	}

	Super::PostEditChangeProperty(PropertyChangedEvent);
}

namespace UE::Dataflow::Private
{
	class FVectorSamplerSurfaceRenderableType : public IRenderableType
	{
		UE_DATAFLOW_IRENDERABLE_PRIMARY_TYPE(FDataflowVectorSampler, Sampler);
		UE_DATAFLOW_IRENDERABLE_RENDER_GROUP(Sampler);
		UE_DATAFLOW_IRENDERABLE_VIEW_MODE(FDataflowConstruction3DViewMode);
		UE_DATAFLOW_IRENDERABLE_SETTINGS(UDataflowVectorSamplerRenderSettings);

	public:
		FVectorSamplerSurfaceRenderableType()
		{
			PointsMaterial = UE::Dataflow::RenderMaterial::GetDataflowPointsMaterial();
			LinesMaterial = UE::Dataflow::RenderMaterial::GetDataflowLinesMaterial();
			MeshMaterial = UE::Dataflow::RenderMaterial::GetDataflowVertexColorMaterial();
		}

		virtual void GetPrimitiveComponents(const FRenderableTypeInstance& Instance, FRenderableComponents& OutComponents) const override
		{
			static FName BaseParentName = TEXT("VectorSampler");
			UPrimitiveComponent* ParentComponent = OutComponents.AddNewComponent<UStaticMeshComponent>(BaseParentName);
			if (!ParentComponent)
			{
				return;
			}

			const UDataflowVectorSamplerRenderSettings* Settings = Instance.GetTypedRenderSettings<UDataflowVectorSamplerRenderSettings>();
			if (Settings && Settings->bRender)
			{
				const FDataflowVectorSampler& InSampler = GetSampler(Instance);

				FBox RenderBounds = InSampler.GetRenderBounds();
				if (Settings->RenderBounds.bOverrideBounds)
				{
					RenderBounds.Min = Settings->RenderBounds.Center - Settings->RenderBounds.Extent;
					RenderBounds.Max = Settings->RenderBounds.Center + Settings->RenderBounds.Extent;
				}

				auto GetColorForNormalizedValue = [&](const float Value, const float Min, const float Max, const FLinearColorRamp& ColorRamp) -> FColor
					{
						if (Max - Min > UE_SMALL_NUMBER)
						{
							const float ValueClamped = FMath::Clamp(Value, Min, Max);
							const float NormalizedValue = (ValueClamped - Min) / (Max - Min);

							FLinearColor Color = ColorRamp.GetLinearColorValue(NormalizedValue);
							return Color.ToFColor(true).WithAlpha(255);
						}
						else
						{
							return FColor::Green;
						}
					};

				TArray<FVector> Points;
				int32 NumPoints = 0;

				FDataflowPoints DataflowPoints;
				GeometryCollection::Facades::FPointsFacade PointsFacade = DataflowPoints.GetPointsFacade();

				if (Settings->DisplayType == EDataflowSamplerRenderSettingsSamplerDisplayType::DisplayType_2D)
				{
					if (PointsFacade.GeneratePointsOnPlane(RenderBounds, int32(Settings->Settings2D.Slice.Plane), Settings->Settings2D.Points.PointSeparation, Settings->Settings2D.Slice.Offset))
					{
						NumPoints = PointsFacade.GetNumPoints();
						if (NumPoints > 0)
						{
							Points = PointsFacade.GetPointsAsArray();

							TArray<FVector3f> Values; Values.SetNumUninitialized(NumPoints);
							InSampler.Sample(TArray<FVector3f>(Points), Values);

							const FName PointComponentName = Instance.GetComponentName(TEXT("VectorSamplerPoints"));
							const FName LineComponentName = Instance.GetComponentName(TEXT("VectorSampler"));

							TArray<FRenderablePoint> RenderablePoints;
							RenderablePoints.SetNumUninitialized(NumPoints);

							TArray<FRenderableLine> RenderableLines;
							RenderableLines.SetNumUninitialized(NumPoints);

							for (int32 Idx = 0; Idx < NumPoints; ++Idx)
							{
								const FColor Color = GetColorForNormalizedValue(Values[Idx].Length(), Settings->Settings2D.Color.Min, Settings->Settings2D.Color.Max, Settings->Settings2D.Color.ColorRamp);

								if (Settings->Settings2D.Points.bShowPoints)
								{
									RenderablePoints[Idx] = FRenderablePoint(Points[Idx], Color, Settings->Settings2D.Points.Size);
								}

								if (Settings->Settings2D.Vectors.bShowVectors)
								{
									FVector VectorToDisplay = FVector(Values[Idx]) * Settings->Settings2D.Vectors.LengthScalar;
									if (Settings->Settings2D.Vectors.bClampLength)
									{
										double Length = VectorToDisplay.Length();

										VectorToDisplay.Normalize();

										double NewLength = Length;
										if (NewLength < double(Settings->Settings2D.Vectors.LengthMin)) NewLength = double(Settings->Settings2D.Vectors.LengthMin);
										if (NewLength > double(Settings->Settings2D.Vectors.LengthMax)) NewLength = double(Settings->Settings2D.Vectors.LengthMax);

										VectorToDisplay *= NewLength;
									}

									RenderableLines[Idx] = FRenderableLine(Points[Idx], Points[Idx] + VectorToDisplay, Color, Settings->Settings2D.Vectors.LineThickness);
								}
							}

							// Render lines
							if (Settings->Settings2D.Vectors.bShowVectors)
							{
								if (ULineSetComponent* LineComponent = OutComponents.AddNewComponent<ULineSetComponent>(LineComponentName, ParentComponent))
								{
									LineComponent->AddLines(RenderableLines);
									LineComponent->SetLineMaterial(LinesMaterial);
								}
							}

							// Render box
							static const FName BoxComponentName = TEXT("RenderBounds");

							if (UBoxComponent* BoxComponent = OutComponents.AddNewComponent<UBoxComponent>(BoxComponentName))
							{
								BoxComponent->SetBoxExtent(RenderBounds.GetExtent());

								FTransform Transform = FTransform::Identity;
								Transform.SetTranslation(RenderBounds.GetCenter());

								BoxComponent->SetWorldTransform(Transform);
							}

							// Render points
							if (Settings->Settings2D.Points.bShowPoints)
							{
								if (UPointSetComponent* PointComponent = OutComponents.AddNewComponent<UPointSetComponent>(PointComponentName, ParentComponent))
								{
									PointComponent->ReservePoints(NumPoints);
									PointComponent->AddPoints(RenderablePoints);

									PointComponent->SetPointMaterial(PointsMaterial);
								}
							}
						}
					}
				}
				else if (Settings->DisplayType == EDataflowSamplerRenderSettingsSamplerDisplayType::DisplayType_3D)
				{
					// Render box
					static const FName BoxComponentName = TEXT("RenderBounds");

					if (UBoxComponent* BoxComponent = OutComponents.AddNewComponent<UBoxComponent>(BoxComponentName))
					{
						BoxComponent->SetBoxExtent(RenderBounds.GetExtent());

						FTransform Transform = FTransform::Identity;
						Transform.SetTranslation(RenderBounds.GetCenter());

						BoxComponent->SetWorldTransform(Transform);
					}

					// Render mesh
					UE::Geometry::FRectangleMeshGenerator RectangleGenerator;

					// Recompute RenderBounds
					FVector Extent = 2.0 * RenderBounds.GetExtent();
					FVector Center = RenderBounds.GetCenter();

					constexpr int32 MaxVertexCountPerDim = 300;

					const double PointSeparation = Settings->Settings3D.Points.PointSeparation;

					FVector NewExtent;
					NewExtent.X = (FMath::CeilToDouble(Extent.X / PointSeparation) + 1.0) * PointSeparation;
					NewExtent.Y = (FMath::CeilToDouble(Extent.Y / PointSeparation) + 1.0) * PointSeparation;
					NewExtent.Z = (FMath::CeilToDouble(Extent.Z / PointSeparation) + 1.0) * PointSeparation;

					FVector Min = Center - 0.5 * NewExtent;
					FVector Max = Center + 0.5 * NewExtent;

					const int32 NumVertsX = FMath::Min(MaxVertexCountPerDim, int32(NewExtent.X / PointSeparation)) + 1;
					const int32 NumVertsY = FMath::Min(MaxVertexCountPerDim, int32(NewExtent.Y / PointSeparation)) + 1;
					const int32 NumVertsZ = FMath::Min(MaxVertexCountPerDim, int32(NewExtent.Z / PointSeparation)) + 1;

					RectangleGenerator.Width = NewExtent.X; RectangleGenerator.Height = NewExtent.Y;
					RectangleGenerator.WidthVertexCount = NumVertsX; RectangleGenerator.HeightVertexCount = NumVertsY;

					UE::Geometry::FDynamicMesh3 DynMesh(&RectangleGenerator.Generate());

					FVector NormalVector;
					TArray<FVector3f> SamplePositions, SampledValues;

					if (Settings->Settings3D.Slice3D.Plane == EDataflowSamplerRenderSettingsSlicePlane::XYPlane)
					{
						MeshTransforms::Translate(DynMesh, Center);

						for (int32 IdxVertex : DynMesh.VertexIndicesItr())
						{
							FVector NewWorldPos = DynMesh.GetVertex(IdxVertex);
							NewWorldPos.Z = Center.Z + Settings->Settings3D.Slice3D.Offset * 0.5 * NewExtent.Z;
							DynMesh.SetVertex(IdxVertex, NewWorldPos);
						}

						// Get vertices in world space for sampling the vector field
						UE::Dataflow::Mesh::GetMeshVertices(&DynMesh, SamplePositions);

						SampledValues.SetNumUninitialized(SamplePositions.Num());
						InSampler.Sample(SamplePositions, SampledValues);

						NormalVector = FVector(0.0, 0.0, 1.0);
					}
					else if (Settings->Settings3D.Slice3D.Plane == EDataflowSamplerRenderSettingsSlicePlane::YZPlane)
					{
						MeshTransforms::Rotate(DynMesh, FRotator(90.0, 0.0, 0.0), FVector(0.0));
						MeshTransforms::Translate(DynMesh, Center);

						for (int32 IdxVertex : DynMesh.VertexIndicesItr())
						{
							FVector NewWorldPos = DynMesh.GetVertex(IdxVertex);
							NewWorldPos.X = Center.X + Settings->Settings3D.Slice3D.Offset * 0.5 * NewExtent.X;
							DynMesh.SetVertex(IdxVertex, NewWorldPos);
						}

						// Get vertices in world space for sampling the vector field
						UE::Dataflow::Mesh::GetMeshVertices(&DynMesh, SamplePositions);

						SampledValues.SetNumUninitialized(SamplePositions.Num());
						InSampler.Sample(SamplePositions, SampledValues);

						NormalVector = FVector(1.0, 0.0, 0.0);
					}
					else if (Settings->Settings3D.Slice3D.Plane == EDataflowSamplerRenderSettingsSlicePlane::ZXPlane)
					{
						MeshTransforms::Rotate(DynMesh, FRotator(0.0, 0.0, 90.0), FVector(0.0));
						MeshTransforms::Translate(DynMesh, Center);

						for (int32 IdxVertex : DynMesh.VertexIndicesItr())
						{
							FVector NewWorldPos = DynMesh.GetVertex(IdxVertex);
							NewWorldPos.Y = Center.Y + Settings->Settings3D.Slice3D.Offset * 0.5 * NewExtent.Y;
							DynMesh.SetVertex(IdxVertex, NewWorldPos);
						}

						// Get vertices in world space for sampling the vector field
						UE::Dataflow::Mesh::GetMeshVertices(&DynMesh, SamplePositions);

						SampledValues.SetNumUninitialized(SamplePositions.Num());
						InSampler.Sample(SamplePositions, SampledValues);

						NormalVector = FVector(0.0, 1.0, 0.0);
					}

					TArray<FLinearColor> ColorArr;
					ColorArr.Reserve(SampledValues.Num());

					for (int32 IdxVertex : DynMesh.VertexIndicesItr())
					{
						FVector SampledVector = FVector(SampledValues[IdxVertex]);
						float SampledVectorLength = SampledVector.Length();
						FVector ScaledSampledVector = SampledVector * Settings->Settings3D.Vectors.LengthScalar;

						double VectorLength = ScaledSampledVector.Length();
						if (Settings->Settings3D.Vectors.bClampLength)
						{
							VectorLength = FMath::Clamp(VectorLength, Settings->Settings3D.Vectors.LengthMin, Settings->Settings3D.Vectors.LengthMax);
						}

						SampledVector.Normalize();

						FVector NewWorldPos;
						if (Settings->Settings3D.Vectors.bDisplaceAlongNormal)
						{
							if (FVector::DotProduct(SampledVector, NormalVector) >= 0.0)
							{
								NewWorldPos = DynMesh.GetVertex(IdxVertex) + NormalVector * VectorLength;
							}
							else
							{
								NewWorldPos = DynMesh.GetVertex(IdxVertex) - NormalVector * VectorLength;
							}
						}
						else
						{
							NewWorldPos = DynMesh.GetVertex(IdxVertex) + SampledVector * VectorLength;
						}

						DynMesh.SetVertex(IdxVertex, NewWorldPos);

						// Set Color
						const FColor Color = GetColorForNormalizedValue(SampledVectorLength, Settings->Settings3D.Color3D.Min, Settings->Settings3D.Color3D.Max, Settings->Settings3D.Color3D.ColorRamp);
						ColorArr.Add(FLinearColor(Color));
					}

					UE::Dataflow::Mesh::AddVertexColorToMesh(DynMesh, ColorArr);

					UE::Geometry::FMeshNormals::QuickRecomputeOverlayNormals(DynMesh);

					const FName ComponentName = Instance.GetComponentName(TEXT("VectorFieldMesh"));
					if (UDynamicMeshComponent* Component = OutComponents.AddNewComponent<UDynamicMeshComponent>(ComponentName))
					{
						Component->SetMesh(MoveTemp(DynMesh));

						if (MeshMaterial)
						{
							Component->SetOverrideRenderMaterial(MeshMaterial);
						}
					}
				}
			}
		}

		UMaterialInterface* PointsMaterial = nullptr;
		UMaterialInterface* LinesMaterial = nullptr;
		UMaterialInterface* MeshMaterial = nullptr;
	};

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

	void RegisterSamplerRenderableTypes()
	{
		UE_DATAFLOW_REGISTER_RENDERABLE_TYPE(FFloatSamplerSurfaceRenderableType);
		UE_DATAFLOW_REGISTER_RENDERABLE_TYPE(FVectorSamplerSurfaceRenderableType);
	}

	///////////////////////////////////////////////////////////////////////////////////////////////////////////////

}