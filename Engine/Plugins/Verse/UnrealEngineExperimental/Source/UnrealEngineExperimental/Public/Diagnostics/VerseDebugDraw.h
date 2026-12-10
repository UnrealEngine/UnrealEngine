// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Colors/VerseColor.h"
#include "EpicGamesTemporary.SpatialMath.gen.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Vector3.h"
#include "VerseValue.h"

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

		/**
		 * Helper method to provide the UObject that is considered the owner of the produced debug data.
		 * Returns null unless VerseDebugDraw.EnableTraceForRemoteDebugging is set.
		 * ContextObject, when it holds an object, wins over the world context of the content scope.
		 * The owner can still change at commit, see RecordOnCommit.
		 */
		const UObject* GetDebugOwnerObject(TOptional<FVerseValue> const& ContextObject) const;

		/** Returns the world context of the content scope of this instance, or of the active content scope when the scope is not set yet. Returns null when neither is available. */
		const UObject* GetScopeWorldContext() const;

		/**
		 * Runs RecordFunction when the current transaction commits, or immediately outside a transaction,
		 * so that a draw in a failure context that rolls back leaves no trace.
		 * DebugOwner owns the record. The world context of the content scope owns it instead when DebugOwner
		 * has no world at commit.
		 */
		void RecordOnCommit(const UObject& DebugOwner, TFunction<void(const UObject* CommittedDebugOwner)> RecordFunction) const;

		void ExecuteForEachPlayerOnCommit(TFunction<void(UControllerComponentDebugDraw&)> Function, const bool bCreateComponents = true);
		
	public:

		void ShowChannel();
		void HideChannel();
		void ClearChannel();
		void Clear();
		void Reset();
		// Natives behind the Verse Draw functions. When VerseDebugDraw.EnableTraceForRemoteDebugging is set, a ContextObject that holds an object owns the recorded primitive.
		// Every draw parameter is mandatory: the Verse wrappers own the defaults.
		void DrawSphereImpl( FVVector3 const& Center, TOptional<FVerseValue> const& ContextObject, double Radius, color const& Color, int64 NumSegments, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double Duration);
		void DrawBoxImpl( FVVector3 const& Center, FVRotation const& Rotation, TOptional<FVerseValue> const& ContextObject, FVVector3 const& Extent, color const& Color, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double Duration);
		void DrawCapsuleImpl( FVVector3 const& Center, FVRotation const& Rotation, TOptional<FVerseValue> const& ContextObject, double Height, double Radius, color const& Color, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double Duration);
		void DrawConeImpl( FVVector3 const& Origin, FVVector3 const& Direction, TOptional<FVerseValue> const& ContextObject, double Height, int64 NumSides, double AngleWidthRadians, double AngleHeightRadians, color const& Color, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double Duration);
		void DrawCylinderImpl( FVVector3 const& Start, FVVector3 const& End, TOptional<FVerseValue> const& ContextObject, int64 NumSegments, double Radius, color const& Color, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double Duration);
		void DrawLineImpl( FVVector3 const& Start, FVVector3 const& End, TOptional<FVerseValue> const& ContextObject, color const& Color, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double Duration);
		void DrawPointImpl( FVVector3 const& Position, TOptional<FVerseValue> const& ContextObject, color const& Color, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double Duration);
		void DrawArrowImpl( FVVector3 const& Start, FVVector3 const& End, TOptional<FVerseValue> const& ContextObject, double ArrowSize, color const& Color, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double Duration);
		void DrawTextImpl( string const& Text, FVVector3 const& Position, TOptional<FVerseValue> const& ContextObject, color const& Color, Edebug_draw_duration_policy DrawDurationPolicy, double Duration, double FontScale, bool DrawDropShadow);

	protected:
		static int32 DrawCount; // How many times we have tried to draw since our last frame
		static int32 LastProcessedFrame; // So we can tell when we are on a new frame and should reset the DrawCount
		static bool bCanSendRateLimitMessage;  // Turn off rate limiting message until it has been long enough
		static int32 NumFramesSinceLastRateLimit; // Keep track of how many frames so we can turn the messaging back on
		bool UpdateAndCheckIfBelowRateLimit();
	};
}
