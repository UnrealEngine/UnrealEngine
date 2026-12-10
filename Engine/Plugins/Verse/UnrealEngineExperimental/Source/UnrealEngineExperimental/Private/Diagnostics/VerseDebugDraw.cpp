// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diagnostics/VerseDebugDraw.h"

#include "Colors/VerseColor.h"
#include "Components/LineBatchComponent.h"
#include "Diagnostics/ControllerComponentDebugDraw.h"
#include "Diagnostics/DiagnosticsLog.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "VerseStm.h"
#include "VerseValue.h"
#include "VerseVM/VVMExecutionBlock.h"

#include "Temporary.Diagnostics.debug_draw_duration_policy.gen.h"
#include "Temporary.Diagnostics.debug_draw_duration_policy.gen.ipp"
#include "Temporary.Diagnostics.debug_draw.gen.ipp"
#include "Temporary.Diagnostics.debug_draw_channel.gen.ipp"
#include "IVersePrintModule.h"
#include "VerseLogging.h"
#include "VisualLogger/VisualLogger.h"

int32 verse::debug_draw::DrawCount = 0;
int32 verse::debug_draw::LastProcessedFrame = 0;
int32 verse::debug_draw::NumFramesSinceLastRateLimit = 0;
bool verse::debug_draw::bCanSendRateLimitMessage = true;
namespace verse
{
	using namespace Colors;
	namespace DebugDraw
	{
		constexpr double DefaultSingleFrameDrawDuration = 0.f;

		int32 FramesBetweenRateLimitMessage = 45;
		static FAutoConsoleVariableRef CVarFramesBetweenRateLimitMessage(TEXT("VerseDebugDraw.FramesBetweenRateLimitMessage")
			, FramesBetweenRateLimitMessage
			, TEXT("Number of frames between sending the message that you are over the debug draw rate limit"));

		int32 DrawLimitPerFrame = 100;
		static FAutoConsoleVariableRef CVarDrawLimitPerFrame(TEXT("VerseDebugDraw.DrawLimitPerFrame")
			, DrawLimitPerFrame
			, TEXT("How many draw calls we allow per frame so that we do not exceed our buffer and crash"));

		bool bEnableTraceForRemoteDebugging = false;
		static FAutoConsoleVariableRef CVarOutputToVisualLogger(TEXT("VerseDebugDraw.EnableTraceForRemoteDebugging")
			, bEnableTraceForRemoteDebugging
			, TEXT("DebugDraw primitives are also traced and can be visualized by a remote RewindDebugger"));
	}

	const UObject* debug_draw::GetDebugOwnerObject(TOptional<FVerseValue> const& ContextObject) const
	{
		if (!DebugDraw::bEnableTraceForRemoteDebugging)
		{
			return nullptr;
		}
		if (ContextObject.IsSet())
		{
			// A context that is not an object has no debug track of its own.
			if (const UObject* ContextOwner = ContextObject.GetValue().ExtractUObject())
			{
				return ContextOwner;
			}
		}
		return GetScopeWorldContext();
	}

	const UObject* debug_draw::GetScopeWorldContext() const
	{
		if (const TSharedPtr<FContentScope> PinnedScope = Scope.Pin())
		{
			return PinnedScope->GetWorldContext();
		}
		// Scope is only set when the first ExecuteForEachPlayerOnCommit commits: until then, use the active content scope, as that function does.
		return FContentScopeGuard::IsActive() ? FContentScopeGuard::GetActiveScope()->GetWorldContext() : nullptr;
	}

	void debug_draw::RecordOnCommit(const UObject& DebugOwner, TFunction<void(const UObject* CommittedDebugOwner)> RecordFunction) const
	{
		// The fallback owner is read now and held weakly: the content scope can be gone when the transaction commits.
		::Verse::Stm::OnCommit([WeakDebugOwner = TWeakObjectPtr<const UObject>(&DebugOwner), WeakFallbackDebugOwner = TWeakObjectPtr<const UObject>(GetScopeWorldContext()), RecordFunction = MoveTemp(RecordFunction)]()
		{
			if (const UObject* CommittedDebugOwner = DiagnosticUtils::ResolveVisualLogOwner(WeakDebugOwner.Get(), WeakFallbackDebugOwner.Get()))
			{
				RecordFunction(CommittedDebugOwner);
			}
		});
	}

	void debug_draw::ExecuteForEachPlayerOnCommit(TFunction<void(UControllerComponentDebugDraw&)> Function, const bool bCreateComponents)
	{
		// Resolve the content scope now rather than in the commit callback: when a native FDecidesContext::Transact
		// drives this, AutoRTFM commits after the caller's scope guard has been popped, leaving no active scope.
		TWeakPtr<FContentScope> RequestScope;
		if (FContentScopeGuard::IsActive())
		{
			RequestScope = FContentScopeGuard::GetActiveScope().ToWeakPtr();
		}

		::Verse::Stm::OnCommit([WeakThis = TWeakObjectPtr<debug_draw>(this), Function = MoveTemp(Function), bCreateComponents, RequestScope]()
		{
			debug_draw* thisPtr = WeakThis.Get();
			if (thisPtr == nullptr)
			{
				return;
			}
			const UWorld* World = nullptr;
			if (thisPtr->Scope.IsValid())
			{
				const UObject* WorldContext = thisPtr->Scope.Pin()->GetWorldContext();;
				World = WorldContext ? WorldContext->GetWorld() : nullptr;
			}
			else if (const TSharedPtr<FContentScope> VerseScope = RequestScope.Pin(); VerseScope && !IsExecutionBlocked())
			{
				const UObject* WorldContext = VerseScope->GetWorldContext();
				World = WorldContext ? WorldContext->GetWorld() : nullptr;
				if (bCreateComponents)
				{
					WeakThis->Scope = RequestScope;
					VerseScope->OnContentScopeCleanup.AddWeakLambda(thisPtr, [thisPtr](bool){ thisPtr->Reset(); });
				}
			}

			if (!World)
			{
				return;
			}
			for (FConstPlayerControllerIterator Iterator = World->GetPlayerControllerIterator(); Iterator; ++Iterator)
			{
				if (APlayerController* PC = Iterator->Get())
				{
					UControllerComponentDebugDraw* FortControllerComponentDebugDraw =  UControllerComponentDebugDraw::GetDebugDraw(*PC);
					if (!FortControllerComponentDebugDraw && bCreateComponents && UControllerComponentDebugDraw::CanInitializeDebugDraw(*PC))
					{
						FortControllerComponentDebugDraw =  UControllerComponentDebugDraw::InitializeDebugDraw(*PC);
					}
					if (FortControllerComponentDebugDraw)
					{
						Function(*FortControllerComponentDebugDraw);
					}
				}
			}
		});
	}
	
	uint32 debug_draw::GetChannelID() const
	{
		const UClass* ChannelClass = Channel->AsUEClassChecked();
		if (!ChannelClass)
		{
			return 0;
		}
		return ChannelClass->GetUniqueID();
	}

	void debug_draw::ShowChannel()
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive())
		{
			return;
		}

		ExecuteForEachPlayerOnCommit([
			ChannelID = GetChannelID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.SetDebugDrawEnabled(true, ChannelID);
		});
	}
	
	void debug_draw::HideChannel()
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive())
		{
			return;
		}

		ExecuteForEachPlayerOnCommit([
			ChannelID = GetChannelID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.SetDebugDrawEnabled(false, ChannelID);
		});
	}

	void debug_draw::DrawSphereImpl(FVVector3 const& Center, TOptional<FVerseValue> const& ContextObject, double Radius, color const& InColor, int64 NumSegments, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = ToFColor(InColor);
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration;

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject(ContextObject))
		{
			RecordOnCommit(*DebugOwner, [SphereCenter = VerseSpatialMath::ToFVector(Center), SphereRadius = Radius, Color](const UObject* CommittedDebugOwner)
			{
				UE_VLOG_SPHERE(CommittedDebugOwner, LogVerseFramework, Display, SphereCenter, SphereRadius, Color, TEXT(""));
			});
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			SphereCenter = VerseSpatialMath::ToFVector(Center), 
			SphereRadius = Radius,
			SphereSegments = NumSegments,
			bPersistentLines, 
			Color,
			SphereThickness = Thickness,
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugSphere(SphereCenter, SphereRadius, SphereSegments, Color, bPersistentLines, Duration, SphereThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawCylinderImpl(FVVector3 const& Start, FVVector3 const& End, TOptional<FVerseValue> const& ContextObject, int64 NumSegments, double Radius, color const& InColor, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = ToFColor(InColor);
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration;

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject(ContextObject))
		{
			RecordOnCommit(*DebugOwner, [CylinderStart = VerseSpatialMath::ToFVector(Start), CylinderEnd = VerseSpatialMath::ToFVector(End), CylinderRadius = Radius, Color](const UObject* CommittedDebugOwner)
			{
				UE_VLOG_CYLINDER(CommittedDebugOwner, LogVerseFramework, Display, CylinderStart, CylinderEnd, CylinderRadius, Color, TEXT(""));
			});
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			CylinderStart = VerseSpatialMath::ToFVector(Start),
			CylinderEnd = VerseSpatialMath::ToFVector(End), 
			CylinderRadius = Radius,
			CylinderSegments = NumSegments,
			bPersistentLines, 
			Color,
			CylinderThickness = Thickness,
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugCylinder(CylinderStart, CylinderEnd, CylinderRadius, CylinderSegments, Color, bPersistentLines, Duration, CylinderThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawConeImpl(FVVector3 const& Origin, FVVector3 const& Direction, TOptional<FVerseValue> const& ContextObject, double Height, int64 NumSides,
						double AngleWidthRadians, double AngleHeightRadians, color const& InColor,
						double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = ToFColor(InColor);
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration;

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject(ContextObject))
		{
			RecordOnCommit(*DebugOwner, [ConeOrigin = VerseSpatialMath::ToFVector(Origin), ConeDirection = VerseSpatialMath::ToFVector(Direction), ConeHeight = Height, ConeAngleWidth = AngleWidthRadians, Color](const UObject* CommittedDebugOwner)
			{
				UE_VLOG_CONE(CommittedDebugOwner, LogVerseFramework, Display, ConeOrigin, ConeDirection, ConeHeight, ConeAngleWidth, Color, TEXT(""));
			});
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			ConeOrigin = VerseSpatialMath::ToFVector(Origin),
			ConeDirection = VerseSpatialMath::ToFVector(Direction), 
			ConeHeight = Height,
			ConeNumSides = NumSides,
			ConeAngleWidth = AngleWidthRadians,
			ConeAngleHeight = AngleHeightRadians,
			bPersistentLines, 
			Color,
			ConeThickness = Thickness,
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugCone(ConeOrigin, ConeDirection, ConeHeight, ConeAngleWidth, ConeAngleHeight,ConeNumSides, Color, bPersistentLines, Duration, ConeThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawBoxImpl(FVVector3 const& Center, FVRotation const& Rotation, TOptional<FVerseValue> const& ContextObject, FVVector3 const& InExtent, color const& InColor, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = ToFColor(InColor);
		// An extent is a size, not a direction: ToFVector negates Left, which would give a box whose Min.Y is above its Max.Y.
		const FVector Extent = VerseSpatialMath::ToFVector(InExtent).GetAbs();
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration;

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject(ContextObject))
		{
			const FBox Box(VerseSpatialMath::ToFVector(Center) - Extent, VerseSpatialMath::ToFVector(Center) + Extent);
			RecordOnCommit(*DebugOwner, [Box, BoxMatrix = Rotation.Quaternion.ToMatrix(), Color](const UObject* CommittedDebugOwner)
			{
				UE_VLOG_OBOX(CommittedDebugOwner, LogVerseFramework, Display, Box, BoxMatrix, Color, TEXT(""));
			});
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			BoxCenter = VerseSpatialMath::ToFVector(Center), 
			Extent,
			Rotation,
			bPersistentLines, 
			Color,
			BoxThickness = Thickness,
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugBox(BoxCenter, Extent, Rotation.Quaternion, Color, bPersistentLines, Duration, BoxThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawCapsuleImpl(FVVector3 const& Center, FVRotation const& Rotation, TOptional<FVerseValue> const& ContextObject, double Height, double Radius, color const& InColor, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = ToFColor(InColor);
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration;

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject(ContextObject))
		{
			RecordOnCommit(*DebugOwner, [CapsuleCenter = VerseSpatialMath::ToFVector(Center), CapsuleHalfHeight = Height * 0.5f, CapsuleRadius = Radius, CapsuleRotation = Rotation.Quaternion, Color](const UObject* CommittedDebugOwner)
			{
				UE_VLOG_CAPSULE(CommittedDebugOwner, LogVerseFramework, Display, CapsuleCenter, CapsuleHalfHeight, CapsuleRadius, CapsuleRotation, Color, TEXT(""));
			});
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			CapsuleCenter = VerseSpatialMath::ToFVector(Center), 
			CapsuleHeight = Height * 0.5f,
			CapsuleRadius = Radius,
			Rotation,
			bPersistentLines, 
			Color,
			CapsuleThickness = Thickness,
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugCapsule(CapsuleCenter, CapsuleHeight, CapsuleRadius, Rotation.Quaternion, Color, bPersistentLines, Duration, CapsuleThickness, ChannelID, InstanceID);
		});
	}
	
	void debug_draw::DrawLineImpl(FVVector3 const& Start, FVVector3 const& End, TOptional<FVerseValue> const& ContextObject, color const& InColor, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = ToFColor(InColor);
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration;

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject(ContextObject))
		{
			RecordOnCommit(*DebugOwner, [LineStart = VerseSpatialMath::ToFVector(Start), LineEnd = VerseSpatialMath::ToFVector(End), Color, LineThickness = Thickness](const UObject* CommittedDebugOwner)
			{
				UE_VLOG_SEGMENT_THICK(CommittedDebugOwner, LogVerseFramework, Display, LineStart, LineEnd, Color, LineThickness, TEXT(""));
			});
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			LineStart = VerseSpatialMath::ToFVector(Start), 
			LineEnd = VerseSpatialMath::ToFVector(End), 
			bPersistentLines, 
			Color,
			LineThickness = Thickness,
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugLine(LineStart, LineEnd, Color, bPersistentLines, Duration, LineThickness, ChannelID, InstanceID);
		});
	}
	
	void debug_draw::DrawPointImpl(FVVector3 const& Position, TOptional<FVerseValue> const& ContextObject, color const& InColor, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = ToFColor(InColor);
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration;

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject(ContextObject))
		{
			RecordOnCommit(*DebugOwner, [PointPosition = VerseSpatialMath::ToFVector(Position), PointThickness = Thickness, Color](const UObject* CommittedDebugOwner)
			{
				UE_VLOG_LOCATION(CommittedDebugOwner, LogVerseFramework, Display, PointPosition, PointThickness, Color, TEXT(""));
			});
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			PointPosition = VerseSpatialMath::ToFVector(Position), 
			bPersistentLines, 
			Color,
			PointThickness = Thickness,
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugPoint(PointPosition, PointThickness, Color, bPersistentLines, Duration, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawArrowImpl(FVVector3 const& Start, FVVector3 const& End, TOptional<FVerseValue> const& ContextObject, double Size, color const& InColor, double Thickness, Edebug_draw_duration_policy DrawDurationPolicy, double InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = ToFColor(InColor);
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration;

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject(ContextObject))
		{
			RecordOnCommit(*DebugOwner, [ArrowStart = VerseSpatialMath::ToFVector(Start), ArrowEnd = VerseSpatialMath::ToFVector(End), Color, ArrowSize = Size](const UObject* CommittedDebugOwner)
			{
				UE_VLOG_ARROW_MAG(CommittedDebugOwner, LogVerseFramework, Display, ArrowStart, ArrowEnd, Color, ArrowSize, TEXT(""));
			});
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			ArrowStart = VerseSpatialMath::ToFVector(Start),
			ArrowEnd = VerseSpatialMath::ToFVector(End),
			ArrowSize = Size,
			bPersistentLines, 
			Color,
			ArrowThickness = Thickness,
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugDirectionalArrow(ArrowStart, ArrowEnd, ArrowSize, Color, bPersistentLines, Duration, ArrowThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawTextImpl(string const& InText, FVVector3 const& InPosition, TOptional<FVerseValue> const& ContextObject, color const& InColor, Edebug_draw_duration_policy DrawDurationPolicy, double InDuration, double InFontScale, bool InDrawDropShadow)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive())
		{
			return;
		}
		const bool bPersistentText = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = ToFColor(InColor);
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? 0.f : InDuration;

#if UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject(ContextObject))
		{
			RecordOnCommit(*DebugOwner, [TextPosition = VerseSpatialMath::ToFVector(InPosition), Color, Text = VerseStringToFString(InText)](const UObject* CommittedDebugOwner)
			{
				UE_VLOG_WORLDTEXT(CommittedDebugOwner, LogVerseFramework, Display, TextPosition, Color, TEXT("%s"), *Text);
			});
		}
#endif // UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED

		ExecuteForEachPlayerOnCommit([
			Text = VerseStringToFString(InText),
			Position = VerseSpatialMath::ToFVector(InPosition),
			Color,
			Duration,
			bPersistentText,
			bDrawShadow = InDrawDropShadow,
			FontScale = InFontScale,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugText(Text, Position, Color, bPersistentText, Duration, bDrawShadow, FontScale, ChannelID, InstanceID);
		});
	}

	void debug_draw::ClearChannel()
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive())
		{
			return;
		}
		
		ExecuteForEachPlayerOnCommit([ChannelID = GetChannelID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.ClearChannel(ChannelID);
		}, false);
	}

	void debug_draw::Clear()
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive())
		{
			return;
		}
		
		ExecuteForEachPlayerOnCommit([ChannelID = GetChannelID(), InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.Clear(ChannelID, InstanceID);
		}, false);
	}

	void debug_draw::Reset()
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive())
		{
			return;
		}
		
		ExecuteForEachPlayerOnCommit([ChannelID = GetChannelID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.Reset(ChannelID);
		}, false);
	}

	bool debug_draw::UpdateAndCheckIfBelowRateLimit()
	{
		//Reset count if we're on the next frame
		if (GFrameCounter != LastProcessedFrame)
		{
			// Keep track of how long it has been since the last time we sent the message
			if (!bCanSendRateLimitMessage)
			{
				NumFramesSinceLastRateLimit += (GFrameCounter - LastProcessedFrame);
				if (NumFramesSinceLastRateLimit >= DebugDraw::FramesBetweenRateLimitMessage)
				{
					bCanSendRateLimitMessage = true;
				}
			}
			DrawCount = 0;
			LastProcessedFrame = GFrameCounter;
		}

		// Increment the count, do not allow more drawing if we are at the limit, and inform the player
		DrawCount++;
		if (DrawCount > DebugDraw::DrawLimitPerFrame)
		{
			// This is used to prevent us from flooding the player with hundreds of messages
			if (bCanSendRateLimitMessage)
			{
				bCanSendRateLimitMessage = false;
				NumFramesSinceLastRateLimit = 0;
				if (IVersePrintModule* VerseModule = FModuleManager::GetModulePtr<IVersePrintModule>("VersePrint"))
				{
					verse::color myColor;
					VerseModule->Print("Rate limit for debug draws reached.  Some debug info will not be drawn.", 2.0f, myColor);
				}
			}
			return true;
		}
		return false;
	}
}
