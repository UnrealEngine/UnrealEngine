// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Colors/VerseColor.h"
#include "EpicGamesTemporary.SpatialMath.gen.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Vector3.h"

// SOL-7637 - There is a clang static analyzer error in this generated header, so we need to suppress it for now.
#ifndef __clang_analyzer__
#include "Temporary.Diagnostics.debug_draw.gen.h"
#endif

#include "Temporary.Diagnostics.debug_draw_channel.gen.h"
#include "Temporary.Diagnostics.debug_draw_duration_policy.gen.h"

class UControllerComponentDebugDraw;

namespace verse
{

	class debug_draw_channel : public UObject
	{
		DEBUG_DRAW_CHANNEL_BODY()
	};

	class debug_draw : public UObject
	{

// SOL-7637 - see above
#ifndef __clang_analyzer__
		
		DEBUG_DRAW_BODY()
#endif
		

		TVal<verse::subtype<debug_draw_channel>> Channel{EDefaultConstructNativeType::UnsafeDoNotUse};

		uint32 GetChannelID() const;
		TWeakPtr<FContentScope> Scope;

		/** Helper method to provide the UObject that is considered the owner of the produce debug data */
		const UObject* GetDebugOwnerObject() const;

		void ExecuteForEachPlayerOnCommit(TFunction<void(UControllerComponentDebugDraw&)> Function, const bool bCreateComponents = true);
		
	public:

		void ShowChannel();
		void HideChannel();
		void ClearChannel();
		void Clear();
		void Reset();
		void DrawSphere( FVVector3 const& Center, TOptional<double> const& Radius, TOptional<color> const& Color, TOptional<int64> const& NumSegments, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& DrawDurationPolicy, TOptional<double> const& Duration);
		void DrawBox( FVVector3 const& Center, FVRotation const& Rotation, TOptional<FVVector3> const& Extent, TOptional<color> const& Color, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& DrawDurationPolicy, TOptional<double> const& Duration);
		void DrawCapsule( FVVector3 const& Center, FVRotation const& Rotation, TOptional<double> const& Height, TOptional<double> const& Radius, TOptional<color> const& Color, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& DrawDurationPolicy, TOptional<double> const& Duration);
		void DrawCone( FVVector3 const& Origin, FVVector3 const& Direction, TOptional<double> const& Height, TOptional<int64> const& NumSides, TOptional<double> const& AngleWidthRadians, TOptional<double> const& AngleHeightRadians, TOptional<color> const& Color, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& DrawDurationPolicy, TOptional<double> const& Duration);
		void DrawCylinder( FVVector3 const& Start, FVVector3 const& End, TOptional<int64> const& NumSegments, TOptional<double> const& Radius, TOptional<color> const& Color, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& DrawDurationPolicy, TOptional<double> const& Duration);
		void DrawLine( FVVector3 const& Start, FVVector3 const& End, TOptional<color> const& Color, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& DrawDurationPolicy, TOptional<double> const& Duration);
		void DrawPoint( FVVector3 const& Position, TOptional<color> const& Color, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& DrawDurationPolicy, TOptional<double> const& Duration);
		void DrawArrow( FVVector3 const& Start, FVVector3 const& End, TOptional<double> const& ArrowSize, TOptional<color> const& Color, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& DrawDurationPolicy, TOptional<double> const& Duration);
		void DrawText( string const& Text, FVVector3 const& Position, TOptional<color> const& Color, TOptional<Edebug_draw_duration_policy> const& DrawDurationPolicy, TOptional<double> const& Duration, TOptional<double> const& FontScale, TOptional<bool> const& DrawDropShadow);

	protected:
		static int32 DrawCount; // How many times we have tried to draw since our last frame
		static int32 LastProcessedFrame; // So we can tell when we are on a new frame and should reset the DrawCount
		static bool bCanSendRateLimitMessage;  // Turn off rate limiting message until it has been long enough
		static int32 NumFramesSinceLastRateLimit; // Keep track of how many frames so we can turn the messaging back on
		bool UpdateAndCheckIfBelowRateLimit();
	};
}
