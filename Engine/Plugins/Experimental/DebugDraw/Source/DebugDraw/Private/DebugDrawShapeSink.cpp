// Copyright Epic Games, Inc. All Rights Reserved.

#include "Debug/DebugDrawShapeSink.h"

// Pulled in for UE_DEBUG_RENDERING_ENABLED only.
#include "VisualLogger/VisualLoggerDefines.h"

#if UE_DEBUG_RENDERING_ENABLED

#include "DebugDraw.h"
#include "DebugDrawLabelPool.h"
#include "Delegates/IDelegateInstance.h"
#include "Engine/EngineTypes.h"
#include "Features/IModularFeatures.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"

namespace UE::DebugDraw::Private
{
	FORCEINLINE EDepthTest TranslateDepthPriority(const uint8 DepthPriority)
	{
		switch (DepthPriority)
		{
		case SDPG_Foreground:
			return EDepthTest::AlwaysOnTop;
		case SDPG_World:
			return EDepthTest::WorldDepth;
		default:
			// Reachable only on a future SDPG_ value that we have not mapped yet; surface the gap in dev builds, fall back to WorldDepth in shipping.
			checkNoEntry();
			return EDepthTest::WorldDepth;
		}
	}

	/**
	 * Plugin-side IDebugDrawShapeSink implementation. Forwards each shape method to UE::DebugDraw::*.
	 * Registered at EndOfEngineInit via FDelayedAutoRegisterHelper so callers querying the modular feature find it without DebugDrawModule.cpp having to call StartupModule machinery.
	 */
	class FDebugDrawShapeSink final : public IDebugDrawShapeSink
	{
	public:
		virtual void DrawLine(const FVector& Start, const FVector& End, const FColor& Color, const float Thickness, const uint8 DepthPriority) override
		{
			UE::DebugDraw::Line(Start, End, Color, Thickness, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawLines(const TArrayView<const FLineSegment> Lines) override
		{
			// Convert sink-side FLineSegment (uint8 SDPG depth) -> UE::DebugDraw::FLineSubmission (EDepthTest) and forward in one batched call.
			// Lines() buckets by destination pool internally so the whole batch costs one fetch_add per pool instead of one per line.
			TArray<UE::DebugDraw::FLineSubmission, TInlineAllocator<32>> Batch;
			for (const FLineSegment& Line : Lines)
			{
				Batch.Add({ Line.Start, Line.End, Line.Color, Line.Thickness, TranslateDepthPriority(Line.DepthPriority) });
			}
			UE::DebugDraw::Lines(Batch);
		}

		virtual void DrawPoint(const FVector& Position, const FColor& Color, const float Size, const uint8 DepthPriority) override
		{
			UE::DebugDraw::Point(Position, Size, Color, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawSphere(const FVector& Center, const float Radius, const int32 Segments, const FColor& Color, const float Thickness, const uint8 DepthPriority) override
		{
			UE::DebugDraw::Sphere(Center, Radius, Segments, Color, Thickness, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawBox(const FVector& Center, const FVector& Extent, const FQuat& Rotation, const FColor& Color, const float Thickness, const uint8 DepthPriority) override
		{
			UE::DebugDraw::Box(Center, Extent, Rotation, Color, Thickness, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawCapsule(const FVector& Center, const float HalfHeight, const float Radius, const FQuat& Rotation, const FColor& Color, const float Thickness, const uint8 DepthPriority) override
		{
			UE::DebugDraw::Capsule(Center, HalfHeight, Radius, Rotation, Color, Thickness, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawCylinder(const FVector& Start, const FVector& End, const float Radius, const int32 Segments, const FColor& Color, const float Thickness, const uint8 DepthPriority) override
		{
			UE::DebugDraw::Cylinder(Start, End, Radius, Segments, Color, Thickness, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawCone(const FVector& Origin, const FVector& Direction, const float Length, const float AngleWidth, const float AngleHeight, const int32 NumSides, const FColor& Color, const float Thickness, const uint8 DepthPriority) override
		{
			UE::DebugDraw::Cone(Origin, Direction, Length, AngleWidth, AngleHeight, NumSides, Color, Thickness, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawCircle(const FVector& Center, const FVector& UpAxis, const float Radius, const int32 NumSides, const FColor& Color, const float Thickness, const uint8 DepthPriority) override
		{
			UE::DebugDraw::Circle(Center, UpAxis, Radius, NumSides, Color, Thickness, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawArrow(const FVector& Start, const FVector& End, const float Mag, const FColor& Color, const uint8 DepthPriority) override
		{
			// Hairline shaft by convention; Mag is arrowhead size, not shaft thickness.
			UE::DebugDraw::Arrow(Start, End, Mag, Color, /*Thickness=*/0.0f, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawCoordinateSystem(const FVector& Location, const FRotator& Rotation, const float Scale, const float Thickness, const uint8 DepthPriority) override
		{
			UE::DebugDraw::CoordinateSystem(Location, Rotation, Scale, Thickness, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawSolidSphere(const FVector& Center, const float Radius, const int32 Segments, const FColor& Color, const uint8 DepthPriority) override
		{
			UE::DebugDraw::SolidSphere(Center, Radius, Segments, Color, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawSolidBox(const FVector& Center, const FVector& Extent, const FQuat& Rotation, const FColor& Color, const uint8 DepthPriority) override
		{
			UE::DebugDraw::SolidBox(Center, Extent, Rotation, Color, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawSolidCylinder(const FVector& Start, const FVector& End, const float Radius, const int32 Segments, const FColor& Color, const uint8 DepthPriority) override
		{
			UE::DebugDraw::SolidCylinder(Start, End, Radius, Segments, Color, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawSolidCapsule(const FVector& Center, const float HalfHeight, const float Radius, const FQuat& Rotation, const FColor& Color, const uint8 DepthPriority) override
		{
			UE::DebugDraw::SolidCapsule(Center, HalfHeight, Radius, Rotation, Color, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawSolidCircle(const FVector& Center, const FVector& UpAxis, const float Radius, const int32 NumSides, const FColor& Color, const uint8 DepthPriority) override
		{
			UE::DebugDraw::SolidCircle(Center, UpAxis, Radius, NumSides, Color, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawSolidCone(const FVector& Origin, const FVector& Direction, const float Length, const float AngleWidth, const float AngleHeight, const int32 NumSides, const FColor& Color, const uint8 DepthPriority) override
		{
			UE::DebugDraw::SolidCone(Origin, Direction, Length, AngleWidth, AngleHeight, NumSides, Color, TranslateDepthPriority(DepthPriority));
		}

		virtual void DrawLabel(const FVector& WorldLocation, const FStringView Description, const FColor& Color, const bool bSkipFrustumCull) override
		{
			// Route every label through the DebugDraw label pool so the top-N keep-nearest cull (vislog.MaxLabelsPerFrame) applies uniformly to every Shape-sink caller.
			// The pool drains via UE::DebugDraw::Text at EDepthTest::AlwaysOnTop in OnEndFrame.
			// Labels share the live-label AOT convention with DrawDebug helpers and FVisualLogger immediate-render.
			const UE::DebugDraw::EFrustumCullPolicy Policy = bSkipFrustumCull
				? UE::DebugDraw::EFrustumCullPolicy::Skip
				: UE::DebugDraw::EFrustumCullPolicy::Apply;
			UE::DebugDraw::EnqueueLabel(WorldLocation, Color, Description, Policy);
		}

		virtual void DrawMesh(const TArrayView<const FVector> Verts, const TArrayView<const int32> Indices, const FColor& Color, const uint8 DepthPriority) override
		{
			// MeshDoubleSided emits each triangle in both windings so the surface stays visible regardless of producer winding.
			UE::DebugDraw::MeshDoubleSided(Verts, Indices, Color, TranslateDepthPriority(DepthPriority));
		}
	};

	static FDebugDrawShapeSink GShapeSink;

	/** Auto-registers GShapeSink at EndOfEngineInit; unregisters on FCoreDelegates::OnEnginePreExit so shutdown is clean. */
	[[maybe_unused]] static FDelayedAutoRegisterHelper GShapeSinkRegistrar(
		EDelayedRegisterRunPhase::EndOfEngineInit,
		[]()
		{
			IModularFeatures::Get().RegisterModularFeature(IDebugDrawShapeSink::GetModularFeatureName(), &GShapeSink);
			// One-shot fire-and-forget: OnEnginePreExit broadcasts exactly once at shutdown so we do not need to track the handle for Remove().
			FCoreDelegates::OnEnginePreExit.AddLambda([]()
			{
				IModularFeatures::Get().UnregisterModularFeature(IDebugDrawShapeSink::GetModularFeatureName(), &GShapeSink);
			});
		});
}

#endif // UE_DEBUG_RENDERING_ENABLED
