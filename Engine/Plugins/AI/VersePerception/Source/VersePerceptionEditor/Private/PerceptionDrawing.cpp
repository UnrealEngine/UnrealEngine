// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionDrawing.h"

#include "Component.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementVisibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "MeshEntityComponent.h"
#include "Perception.spatial_sense_detector.gen.h"
#include "Perception.spatial_sense_emitter.gen.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneManagement.h"
#include "ShowFlags.h"
#include "SightDetectorConfig.h"
#include "SightPerceptionComponents.h"
#include "SpatialSenseProxy.h"
#include "TransformEntityComponent.h"

#define LOCTEXT_NAMESPACE "VersePerceptionEditor"

namespace UE::VersePerception::Editor
{

namespace PerceptionDrawingLocals
{
	/** The "Perception" viewport show flag, in the Developer group, off by default. */
	TCustomShowFlag<> GPerceptionShowFlag(TEXT("Perception"), false /*DefaultEnabled*/, SFG_Developer, LOCTEXT("PerceptionShowFlag", "Perception"));

	/** Acquire cone. */
	constexpr FColor SightConeColor(255, 220, 0);

	/** Acquire cone of a detector with an active detection. */
	constexpr FColor SightAlertColor(255, 50, 50);

	/** Hysteresis cone. */
	constexpr FColor SightHysteresisColor(190, 150, 40);

	/** A volume's collision, or its AABB when that is the whole region. */
	constexpr FColor VolumeColor(70, 170, 210);

	/** An AABB that clips the collision drawn inside it. */
	constexpr FColor VolumeAabbClipColor(255, 0, 200);

	/** A volume whose containment against its collision is unknown. */
	constexpr FColor VolumeUnresolvedColor(255, 40, 40);

	/** Centimeters the collision may extend past the AABB before the AABB is drawn. */
	constexpr double AabbClipTolerance = 1.0;

	/** Segments in each cap's rim circle. */
	constexpr int32 RimSides = 32;

	/** Edge lines drawn between a shell's inner and outer caps. */
	constexpr int32 SpokeCount = 8;

	/** Segments in each cap arc. */
	constexpr int32 ArcSections = 24;

	/** Line thickness of the acquire cone. */
	constexpr float ConeThickness = 2.5f;

	/** Segments in a marker's ring. */
	constexpr int32 RingSides = 24;

	/** Line thickness of a marker's ring. */
	constexpr float RingThickness = 2.f;

	/** Length of each dash in a dashed line, in centimeters. */
	constexpr float DashSize = 20.f;

	/** Whether Component's row is hidden in the editor's visibility column. */
	bool IsHiddenInEditor(const verse::component& Component)
	{
		using namespace UE::Editor::DataStorage;

		const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		const ICoreProvider* Storage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Compatibility == nullptr || Storage == nullptr)
		{
			return false;
		}

		const FVisibleInEditorColumn* Visibility = Storage->GetColumn<FVisibleInEditorColumn>(Compatibility->FindRowWithCompatibleObject(&Component));
		return Visibility != nullptr && !Visibility->bIsVisibleInEditor;
	}

	/** Transform with its scale removed. */
	FTransform RemoveScaling(const FTransform& Transform)
	{
		FTransform Unscaled = Transform;
		Unscaled.RemoveScaling();
		return Unscaled;
	}

	/** Draws the arc of Radius around Center from -HalfAngle to HalfAngle off Forward, toward Side. */
	void DrawThickArc(FPrimitiveDrawInterface& PDI, const FVector& Center, const FVector& Forward, const FVector& Side, double HalfAngle, double Radius, const FColor& Color, float Thickness)
	{
		FVector Previous = Center + (Forward * FMath::Cos(-HalfAngle) + Side * FMath::Sin(-HalfAngle)) * Radius;
		for (int32 Section = 1; Section <= ArcSections; ++Section)
		{
			const double Angle = -HalfAngle + 2.0 * HalfAngle * Section / ArcSections;
			const FVector Next = Center + (Forward * FMath::Cos(Angle) + Side * FMath::Sin(Angle)) * Radius;
			PDI.DrawLine(Previous, Next, Color, SDPG_World, Thickness);
			Previous = Next;
		}
	}

	/** Draws the spherical cap of Radius within HalfAngle of the cone axis: its rim circle and two arcs. */
	void DrawSphericalCap(FPrimitiveDrawInterface& PDI, const FTransform& ConeToWorld, double Radius, double HalfAngle, const FColor& Color, float Thickness)
	{
		const FVector Apex = ConeToWorld.GetLocation();
		const FVector Forward = ConeToWorld.GetUnitAxis(EAxis::X);
		const FVector Right = ConeToWorld.GetUnitAxis(EAxis::Y);
		const FVector Up = ConeToWorld.GetUnitAxis(EAxis::Z);

		const double RimRadius = Radius * FMath::Sin(HalfAngle);
		if (RimRadius > UE_KINDA_SMALL_NUMBER)
		{
			DrawCircle(&PDI, Apex + Forward * (Radius * FMath::Cos(HalfAngle)), Right, Up, Color, RimRadius, RimSides, SDPG_World, Thickness);
		}

		DrawThickArc(PDI, Apex, Forward, Right, HalfAngle, Radius, Color, Thickness);
		DrawThickArc(PDI, Apex, Forward, Up, HalfAngle, Radius, Color, Thickness);
	}

	/** Draws the region between spherical caps of radius InnerRadius and OuterRadius within HalfAngle, for any half-angle up to pi. */
	void DrawConeShell(FPrimitiveDrawInterface& PDI, const FTransform& ConeToWorld, double InnerRadius, double OuterRadius, double HalfAngle, const FColor& Color, float Thickness)
	{
		if (OuterRadius <= FMath::Max(InnerRadius, UE_KINDA_SMALL_NUMBER))
		{
			return;
		}

		DrawSphericalCap(PDI, ConeToWorld, OuterRadius, HalfAngle, Color, Thickness);
		if (InnerRadius > UE_KINDA_SMALL_NUMBER)
		{
			DrawSphericalCap(PDI, ConeToWorld, InnerRadius, HalfAngle, Color, Thickness);
		}

		const FVector Apex = ConeToWorld.GetLocation();
		const FVector Forward = ConeToWorld.GetUnitAxis(EAxis::X);
		const FVector Right = ConeToWorld.GetUnitAxis(EAxis::Y);
		const FVector Up = ConeToWorld.GetUnitAxis(EAxis::Z);
		const double SinHalfAngle = FMath::Sin(HalfAngle);
		const double CosHalfAngle = FMath::Cos(HalfAngle);
		for (int32 Spoke = 0; Spoke < SpokeCount; ++Spoke)
		{
			const double Phi = UE_DOUBLE_TWO_PI * Spoke / SpokeCount;
			const FVector Direction = Forward * CosHalfAngle + (Right * FMath::Cos(Phi) + Up * FMath::Sin(Phi)) * SinHalfAngle;
			PDI.DrawLine(Apex + Direction * InnerRadius, Apex + Direction * OuterRadius, Color, SDPG_World, Thickness);
		}
	}

	/** The convex's bounding box in mesh space. */
	FBox GetConvexLocalBox(const Chaos::FConvex& Convex)
	{
		const Chaos::FConvex::FAABB3Type LocalBox = Convex.GetLocalBoundingBox();
		return FBox(FVector(LocalBox.Min()), FVector(LocalBox.Max()));
	}

	/** Draws the convex's face loops, or its oriented local bounds when it has no structure data. */
	void DrawConvexFaces(FPrimitiveDrawInterface& PDI, const Chaos::FConvex& Convex, const FTransform& MeshToWorld, const FColor& Color)
	{
		if (!Convex.HasStructureData())
		{
			DrawWireBox(&PDI, MeshToWorld.ToMatrixWithScale(), GetConvexLocalBox(Convex), VolumeUnresolvedColor, SDPG_World);
			return;
		}

		TSet<TPair<int32, int32>> DrawnEdges;
		for (int32 Plane = 0; Plane < Convex.NumPlanes(); ++Plane)
		{
			const int32 NumFaceVertices = Convex.NumPlaneVertices(Plane);
			for (int32 Corner = 0; Corner < NumFaceVertices; ++Corner)
			{
				const int32 A = Convex.GetPlaneVertex(Plane, Corner);
				const int32 B = Convex.GetPlaneVertex(Plane, (Corner + 1) % NumFaceVertices);
				bool bAlreadyDrawn = false;
				DrawnEdges.Add(TPair<int32, int32>(FMath::Min(A, B), FMath::Max(A, B)), &bAlreadyDrawn);
				if (A != B && !bAlreadyDrawn)
				{
					PDI.DrawLine(MeshToWorld.TransformPosition(FVector(Convex.GetVertex(A))), MeshToWorld.TransformPosition(FVector(Convex.GetVertex(B))), Color, SDPG_World);
				}
			}
		}
	}

	/** The straight capsule ChaosInterface::CreateGeometry queries for a tapered capsule, or a sphere when it has no length. */
	struct FTaperedCapsuleQueryShape
	{
		/** Builds the query shape for Elem under the mesh's Scale3D. */
		explicit FTaperedCapsuleQueryShape(const FKTaperedCapsuleElem& Elem, const FVector& Scale3D)
		{
			const FKTaperedCapsuleElem Scaled = Elem.GetFinalScaled(Scale3D, FTransform::Identity);
			bIsSphere = Scaled.Length * 0.5f < UE_KINDA_SMALL_NUMBER;
			Sphere = FKSphereElem(FMath::Max(Scaled.Radius0, Scaled.Radius1));
			Sphere.Center = Scaled.Center;
			Capsule = FKSphylElem(0.5f * (Scaled.Radius0 + Scaled.Radius1), Scaled.Length);
			Capsule.Center = Scaled.Center;
			Capsule.Rotation = Scaled.Rotation;
		}

		/** Draws the shape's wireframe under the mesh's unscaled transform. */
		void DrawWire(FPrimitiveDrawInterface& PDI, const FTransform& ParentTM, const FColor& Color) const
		{
			if (bIsSphere)
			{
				Sphere.DrawElemWire(&PDI, Sphere.GetTransform() * ParentTM, FVector::OneVector, Color);
			}
			else
			{
				Capsule.DrawElemWire(&PDI, Capsule.GetTransform() * ParentTM, FVector::OneVector, Color);
			}
		}

		/** World bounds of the shape under the mesh's unscaled transform. */
		FBox CalcAABB(const FTransform& ParentTM) const
		{
			return bIsSphere ? Sphere.CalcAABB(ParentTM, 1.0f) : Capsule.CalcAABB(ParentTM, 1.0f);
		}

		/** Sphere of the larger end radius, used when the capsule has no length. */
		FKSphereElem Sphere;

		/** Straight capsule of the mean end radius, already scaled. */
		FKSphylElem Capsule;

		/** True when Sphere is the query shape, false when Capsule is. */
		bool bIsSphere = false;
	};

	/** Places each shape as ChaosInterface::CreateGeometry does; a convex takes the mesh transform alone. */
	void DrawCollisionWire(FPrimitiveDrawInterface& PDI, const FVolumeCollision& Collision, const FTransform& MeshToWorld, const FColor& Color)
	{
		const FVector Scale3D = MeshToWorld.GetScale3D();
		const FTransform ParentTM = RemoveScaling(MeshToWorld);

		for (const FKSphereElem& Elem : Collision.Spheres)
		{
			FTransform ElemTM = Elem.GetTransform();
			ElemTM.ScaleTranslation(Scale3D);
			Elem.DrawElemWire(&PDI, ElemTM * ParentTM, Scale3D, Color);
		}

		for (const FKBoxElem& Elem : Collision.Boxes)
		{
			Elem.DrawElemWire(&PDI, Elem.GetFinalScaled(Scale3D, FTransform::Identity).GetTransform() * ParentTM, Scale3D, Color);
		}

		for (const FKSphylElem& Elem : Collision.Sphyls)
		{
			Elem.DrawElemWire(&PDI, Elem.GetFinalScaled(Scale3D, FTransform::Identity).GetTransform() * ParentTM, Scale3D, Color);
		}

		for (const FKTaperedCapsuleElem& Elem : Collision.TaperedCapsules)
		{
			FTaperedCapsuleQueryShape(Elem, Scale3D).DrawWire(PDI, ParentTM, Color);
		}

		for (const Chaos::FConvexPtr& Convex : Collision.Convexes)
		{
			DrawConvexFaces(PDI, *Convex, MeshToWorld, Color);
		}
	}

	/** World bounds of every shape DrawCollisionWire draws for Collision. */
	FBox CalcCollisionBounds(const FVolumeCollision& Collision, const FTransform& MeshToWorld)
	{
		const FVector Scale3D = MeshToWorld.GetScale3D();
		const FTransform ParentTM = RemoveScaling(MeshToWorld);

		FBox Bounds(ForceInit);
		for (const FKSphereElem& Elem : Collision.Spheres)
		{
			Bounds += Elem.GetFinalScaled(Scale3D, FTransform::Identity).CalcAABB(ParentTM, 1.0f);
		}
		for (const FKBoxElem& Elem : Collision.Boxes)
		{
			Bounds += Elem.GetFinalScaled(Scale3D, FTransform::Identity).CalcAABB(ParentTM, 1.0f);
		}
		for (const FKSphylElem& Elem : Collision.Sphyls)
		{
			Bounds += Elem.GetFinalScaled(Scale3D, FTransform::Identity).CalcAABB(ParentTM, 1.0f);
		}
		for (const FKTaperedCapsuleElem& Elem : Collision.TaperedCapsules)
		{
			Bounds += FTaperedCapsuleQueryShape(Elem, Scale3D).CalcAABB(ParentTM);
		}
		for (const Chaos::FConvexPtr& Convex : Collision.Convexes)
		{
			if (!Convex->HasStructureData())
			{
				Bounds += GetConvexLocalBox(*Convex).TransformBy(MeshToWorld);
			}
			for (int32 VertexIndex = 0; VertexIndex < Convex->NumVertices(); ++VertexIndex)
			{
				Bounds += MeshToWorld.TransformPosition(FVector(Convex->GetVertex(VertexIndex)));
			}
		}
		return Bounds;
	}

	/** Whether Mesh is visible, enabled and not hidden in the editor. */
	bool RendersInEditor(verse::mesh_component& Mesh)
	{
		return Mesh.IsVisible() && Mesh.IsEnabled().IsSet() && !IsHiddenInEditor(Mesh);
	}

	/** Whether Participant is the first spatial participant on Entity that is not hidden in the editor. */
	bool IsFirstShownSpatialParticipant(const verse::component& Participant, const verse::entity& Entity)
	{
		const TArray<TNonNullPtr<verse::component>> Components = Entity.GetComponents();
		const TNonNullPtr<verse::component>* FirstParticipant = Components.FindByPredicate([](const TNonNullPtr<verse::component>& Component)
		{
			return IsSpatialParticipant(*Component) && !IsHiddenInEditor(*Component);
		});
		return FirstParticipant != nullptr && FirstParticipant->Get() == &Participant;
	}
}

bool IsPerceptionShowFlagEnabled(const FEngineShowFlags& ShowFlags)
{
	return PerceptionDrawingLocals::GPerceptionShowFlag.IsEnabled(ShowFlags);
}

FColor GetVolumeColor()
{
	return PerceptionDrawingLocals::VolumeColor;
}

FColor GetVolumeAabbClipColor()
{
	return PerceptionDrawingLocals::VolumeAabbClipColor;
}

bool TryMakeSightConeDrawData(const verse::sight_detector_component& Detector, FSightConeDrawData& OutCone)
{
	const verse::entity* Entity = Detector.IsInEntity() && !PerceptionDrawingLocals::IsHiddenInEditor(Detector) ? Detector.GetEntity() : nullptr;
	const verse::transform_component* Transform = Entity != nullptr ? verse::transform_component::GetNearestTransformComponent(Entity) : nullptr;
	if (Transform == nullptr)
	{
		return false;
	}

	UE::VersePerception::FSightDetectorCone SenseCone;
	if (!UE::VersePerception::ReadSightDetectorCone(&Detector, SenseCone))
	{
		return false;
	}

	OutCone.ConeToWorld = PerceptionDrawingLocals::RemoveScaling(Transform->GetGlobalFTransform());
	OutCone.HalfAngle = FMath::DegreesToRadians(static_cast<double>(SenseCone.PeripheralVisionAngleDegrees));
	OutCone.LoseHalfAngle = FMath::Min(FMath::DegreesToRadians(static_cast<double>(SenseCone.LosePeripheralVisionAngleDegrees)), UE_DOUBLE_PI);
	OutCone.Range = SenseCone.SightRadius;
	OutCone.LoseRange = SenseCone.LoseSightRadius;
	OutCone.NearClipRadius = SenseCone.NearClippingRadius;
	return true;
}

bool IsSpatialParticipant(const verse::component& Component)
{
	const UClass* Class = Component.GetClass();
	return Class->ImplementsInterface(verse::spatial_sense_emitter::StaticClass())
		|| Class->ImplementsInterface(verse::spatial_sense_detector::StaticClass());
}

bool TryMakeVolumeDrawData(const verse::component& Participant, FVolumeDrawData& OutVolume)
{
	using namespace PerceptionDrawingLocals;

	const verse::entity* Entity = Participant.IsInEntity() && !IsHiddenInEditor(Participant) ? Participant.GetEntity() : nullptr;
	if (Entity == nullptr || !IsFirstShownSpatialParticipant(Participant, *Entity))
	{
		return false;
	}

	FSenseRegion Region;
	TOptional<verse::mesh_component*> VolumeMesh;
	if (!UE::VersePerception::ResolveSpatialSenseRegion(Participant, Region, VolumeMesh) || !VolumeMesh.IsSet() || RendersInEditor(*VolumeMesh.GetValue()))
	{
		return false;
	}

	verse::mesh_component& Mesh = *VolumeMesh.GetValue();
	OutVolume.MeshToWorld = Mesh.GetTransform();
	OutVolume.WorldAabb = FBox(FVector(Region.AabbMin), FVector(Region.AabbMax));
	OutVolume.bQueryable = Region.bQueryable;
	if (OutVolume.bQueryable && Mesh.IsEnabled().IsSet())
	{
		GatherQueryCollision(Mesh, OutVolume.Collision);
	}
	return true;
}

FBox CalcSightConeBounds(const FSightConeDrawData& Cone)
{
	const double Extent = FMath::Max(Cone.LoseRange, Cone.NearClipRadius);
	return FBox::BuildAABB(Cone.ConeToWorld.GetLocation(), FVector(Extent));
}

FBox CalcVolumeBounds(const FVolumeDrawData& Volume)
{
	FBox Bounds = Volume.WorldAabb;
	if (Volume.bQueryable)
	{
		Bounds += PerceptionDrawingLocals::CalcCollisionBounds(Volume.Collision, Volume.MeshToWorld);
	}
	return Bounds;
}

void DrawSightCone(FPrimitiveDrawInterface& PDI, const FSightConeDrawData& Cone)
{
	using namespace PerceptionDrawingLocals;

	DrawConeShell(PDI, Cone.ConeToWorld, Cone.NearClipRadius, Cone.Range, Cone.HalfAngle, Cone.bAlert ? SightAlertColor : SightConeColor, ConeThickness);

	if (Cone.LoseRange > Cone.Range || Cone.LoseHalfAngle > Cone.HalfAngle)
	{
		DrawConeShell(PDI, Cone.ConeToWorld, Cone.NearClipRadius, Cone.LoseRange, Cone.LoseHalfAngle, SightHysteresisColor, 0.0f);
	}
}

void DrawVolume(FPrimitiveDrawInterface& PDI, const FVolumeDrawData& Volume)
{
	using namespace PerceptionDrawingLocals;

	const FBox& WorldAabb = Volume.WorldAabb;

	if (!Volume.bQueryable || Volume.Collision.IsEmpty())
	{
		if (WorldAabb.IsValid)
		{
			DrawWireBox(&PDI, WorldAabb, Volume.bQueryable ? VolumeUnresolvedColor : VolumeColor, SDPG_World);
		}
		return;
	}

	DrawCollisionWire(PDI, Volume.Collision, Volume.MeshToWorld, VolumeColor);

	if (WorldAabb.IsValid && !WorldAabb.ExpandBy(AabbClipTolerance).IsInsideOrOn(CalcCollisionBounds(Volume.Collision, Volume.MeshToWorld)))
	{
		DrawWireBox(&PDI, WorldAabb, VolumeAabbClipColor, SDPG_World);
	}
}

void DrawLine(FPrimitiveDrawInterface& PDI, const FLineDrawData& Line)
{
	if (Line.bDashed)
	{
		DrawDashedLine(&PDI, Line.Start, Line.End, Line.Color, PerceptionDrawingLocals::DashSize, SDPG_World);
	}
	else
	{
		PDI.DrawLine(Line.Start, Line.End, Line.Color, SDPG_World, Line.Thickness);
	}
}

void DrawMarker(FPrimitiveDrawInterface& PDI, const FMarkerDrawData& Marker)
{
	PDI.DrawPoint(Marker.Location, Marker.Color, Marker.Size, SDPG_World);
	if (Marker.RingRadius > 0.f)
	{
		DrawCircle(&PDI, Marker.Location, FVector::XAxisVector, FVector::YAxisVector, Marker.Color, Marker.RingRadius, PerceptionDrawingLocals::RingSides, SDPG_World, PerceptionDrawingLocals::RingThickness);
	}
}

} // namespace UE::VersePerception::Editor

#undef LOCTEXT_NAMESPACE
