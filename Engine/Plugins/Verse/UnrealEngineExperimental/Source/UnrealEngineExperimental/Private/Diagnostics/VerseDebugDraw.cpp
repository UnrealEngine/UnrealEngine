// Copyright Epic Games, Inc. All Rights Reserved.

#include "Diagnostics/VerseDebugDraw.h"

#include "Colors/VerseColor.h"
#include "Components/LineBatchComponent.h"
#include "Diagnostics/ControllerComponentDebugDraw.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "VerseStm.h"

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
		constexpr double DefaultFiniteDrawDuration = 5.0f;
		constexpr double DefaultSingleFrameDrawDuration = 0.f;
		constexpr double DefaultDrawSize = 100.0f;
		constexpr double DefaultThickness = 0.0f;
		constexpr Edebug_draw_duration_policy DefaultDrawDurationPolicy = Edebug_draw_duration_policy::FiniteDuration;
		static const FColor DefaultDrawColor = FColor::Yellow;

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

	const UObject* debug_draw::GetDebugOwnerObject() const
	{
		return (DebugDraw::bEnableTraceForRemoteDebugging && Scope.IsValid() ? Scope.Pin()->GetWorldContext() : nullptr);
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
			else if (const TSharedPtr<FContentScope> VerseScope = RequestScope.Pin(); VerseScope && !FExecutionContext::IsExecutionBlocked())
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

	void debug_draw::DrawSphere(FVVector3 const& Center, TOptional<double> const& Radius, TOptional<color> const& InColor, TOptional<int64> const& NumSegments, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& InDrawDurationPolicy, TOptional<double> const& InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const Edebug_draw_duration_policy DrawDurationPolicy = InDrawDurationPolicy.Get(DebugDraw::DefaultDrawDurationPolicy);
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = InColor.IsSet() ? ToFColor(InColor.GetValue()) : DebugDraw::DefaultDrawColor;
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration.Get(DebugDraw::DefaultFiniteDrawDuration);

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject())
		{
			UE_VLOG_SPHERE(DebugOwner, LogVerseFramework, Display, VerseSpatialMath::ToFVector(Center), Radius.Get(DebugDraw::DefaultDrawSize), Color, TEXT(""));
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			SphereCenter = VerseSpatialMath::ToFVector(Center), 
			SphereRadius = Radius.Get(DebugDraw::DefaultDrawSize),
			SphereSegments = NumSegments.Get(12),
			bPersistentLines, 
			Color,
			SphereThickness = Thickness.Get(DebugDraw::DefaultThickness),
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugSphere(SphereCenter, SphereRadius, SphereSegments, Color, bPersistentLines, Duration, SphereThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawCylinder(FVVector3 const& Start, FVVector3 const& End, TOptional<int64> const& NumSegments, TOptional<double> const& Radius, TOptional<color> const& InColor, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& InDrawDurationPolicy, TOptional<double> const& InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const Edebug_draw_duration_policy DrawDurationPolicy = InDrawDurationPolicy.Get(DebugDraw::DefaultDrawDurationPolicy);
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = InColor.IsSet() ? ToFColor(InColor.GetValue()) : DebugDraw::DefaultDrawColor;
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration.Get(DebugDraw::DefaultFiniteDrawDuration);

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject())
		{
			UE_VLOG_CYLINDER(DebugOwner, LogVerseFramework, Display, VerseSpatialMath::ToFVector(Start), VerseSpatialMath::ToFVector(End), Radius.Get(DebugDraw::DefaultDrawSize), Color, TEXT(""));
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			CylinderStart = VerseSpatialMath::ToFVector(Start),
			CylinderEnd = VerseSpatialMath::ToFVector(End), 
			CylinderRadius = Radius.Get(DebugDraw::DefaultDrawSize),
			CylinderSegments = NumSegments.Get(12),
			bPersistentLines, 
			Color,
			CylinderThickness = Thickness.Get(DebugDraw::DefaultThickness),
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugCylinder(CylinderStart, CylinderEnd, CylinderRadius, CylinderSegments, Color, bPersistentLines, Duration, CylinderThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawCone(FVVector3 const& Origin, FVVector3 const& Direction, TOptional<double> const& Height, TOptional<int64> const& NumSides,
						TOptional<double> const& AngleWidthRadians, TOptional<double> const& AngleHeightRadians, TOptional<color> const& InColor,
						TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& InDrawDurationPolicy, TOptional<double> const& InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const Edebug_draw_duration_policy DrawDurationPolicy = InDrawDurationPolicy.Get(DebugDraw::DefaultDrawDurationPolicy);
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = InColor.IsSet() ? ToFColor(InColor.GetValue()) : DebugDraw::DefaultDrawColor;
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration.Get(DebugDraw::DefaultFiniteDrawDuration);

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject())
		{
			UE_VLOG_CONE(DebugOwner, LogVerseFramework, Display, VerseSpatialMath::ToFVector(Origin), VerseSpatialMath::ToFVector(Direction), Height.Get(DebugDraw::DefaultDrawSize), AngleWidthRadians.Get(UE_PI / 4.f), Color, TEXT(""));
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			ConeOrigin = VerseSpatialMath::ToFVector(Origin),
			ConeDirection = VerseSpatialMath::ToFVector(Direction), 
			ConeHeight = Height.Get(DebugDraw::DefaultDrawSize),
			ConeNumSides = NumSides.Get(12),
			ConeAngleWidth = AngleWidthRadians.Get(UE_PI / 4.f),
			ConeAngleHeight = AngleHeightRadians.Get(UE_PI / 4.f),
			bPersistentLines, 
			Color,
			ConeThickness = Thickness.Get(DebugDraw::DefaultThickness),
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugCone(ConeOrigin, ConeDirection, ConeHeight, ConeAngleWidth, ConeAngleHeight,ConeNumSides, Color, bPersistentLines, Duration, ConeThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawBox(FVVector3 const& Center, FVRotation const& Rotation, TOptional<FVVector3> const& InExtent, TOptional<color> const& InColor, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& InDrawDurationPolicy, TOptional<double> const& InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const Edebug_draw_duration_policy DrawDurationPolicy = InDrawDurationPolicy.Get(DebugDraw::DefaultDrawDurationPolicy);
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = InColor.IsSet() ? ToFColor(InColor.GetValue()) : DebugDraw::DefaultDrawColor;
		const FVector Extent = InExtent.IsSet() ? VerseSpatialMath::ToFVector(InExtent.GetValue()) : FVector(DebugDraw::DefaultDrawSize,DebugDraw::DefaultDrawSize,DebugDraw::DefaultDrawSize );
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration.Get(DebugDraw::DefaultFiniteDrawDuration);

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject())
		{
			const FBox Box(VerseSpatialMath::ToFVector(Center) - Extent, VerseSpatialMath::ToFVector(Center) + Extent);
			UE_VLOG_OBOX(DebugOwner, LogVerseFramework, Display, Box, Rotation.Quaternion.ToMatrix(), Color, TEXT(""));
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			BoxCenter = VerseSpatialMath::ToFVector(Center), 
			Extent,
			Rotation,
			bPersistentLines, 
			Color,
			BoxThickness = Thickness.Get(DebugDraw::DefaultThickness),
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugBox(BoxCenter, Extent, Rotation.Quaternion, Color, bPersistentLines, Duration, BoxThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawCapsule(FVVector3 const& Center, FVRotation const& Rotation, TOptional<double> const& Height, TOptional<double> const& Radius, TOptional<color> const& InColor, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& InDrawDurationPolicy, TOptional<double> const& InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const Edebug_draw_duration_policy DrawDurationPolicy = InDrawDurationPolicy.Get(DebugDraw::DefaultDrawDurationPolicy);
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = InColor.IsSet() ? ToFColor(InColor.GetValue()) : DebugDraw::DefaultDrawColor;
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration.Get(DebugDraw::DefaultFiniteDrawDuration);

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject())
		{
			UE_VLOG_CAPSULE(DebugOwner, LogVerseFramework, Display, VerseSpatialMath::ToFVector(Center), Height.Get(DebugDraw::DefaultDrawSize) * 0.5f, Radius.Get(25.f), Rotation.Quaternion, Color, TEXT(""));
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			CapsuleCenter = VerseSpatialMath::ToFVector(Center), 
			CapsuleHeight = Height.Get(DebugDraw::DefaultDrawSize) * 0.5f,
			CapsuleRadius = Radius.Get(25.f),
			Rotation,
			bPersistentLines, 
			Color,
			CapsuleThickness = Thickness.Get(DebugDraw::DefaultThickness),
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugCapsule(CapsuleCenter, CapsuleHeight, CapsuleRadius, Rotation.Quaternion, Color, bPersistentLines, Duration, CapsuleThickness, ChannelID, InstanceID);
		});
	}
	
	void debug_draw::DrawLine(FVVector3 const& Start, FVVector3 const& End, TOptional<color> const& InColor, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& InDrawDurationPolicy, TOptional<double> const& InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const Edebug_draw_duration_policy DrawDurationPolicy = InDrawDurationPolicy.Get(DebugDraw::DefaultDrawDurationPolicy);
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = InColor.IsSet() ? ToFColor(InColor.GetValue()) : DebugDraw::DefaultDrawColor;
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration.Get(DebugDraw::DefaultFiniteDrawDuration);

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject())
		{
			UE_VLOG_SEGMENT_THICK(DebugOwner, LogVerseFramework, Display, VerseSpatialMath::ToFVector(Start), VerseSpatialMath::ToFVector(End), Color, Thickness.Get(DebugDraw::DefaultThickness), TEXT(""));
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			LineStart = VerseSpatialMath::ToFVector(Start), 
			LineEnd = VerseSpatialMath::ToFVector(End), 
			bPersistentLines, 
			Color,
			LineThickness = Thickness.Get(DebugDraw::DefaultThickness),
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugLine(LineStart, LineEnd, Color, bPersistentLines, Duration, LineThickness, ChannelID, InstanceID);
		});
	}
	
	void debug_draw::DrawPoint(FVVector3 const& Position, TOptional<color> const& InColor, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& InDrawDurationPolicy, TOptional<double> const& InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const Edebug_draw_duration_policy DrawDurationPolicy = InDrawDurationPolicy.Get(DebugDraw::DefaultDrawDurationPolicy);
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = InColor.IsSet() ? ToFColor(InColor.GetValue()) : DebugDraw::DefaultDrawColor;
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration.Get(DebugDraw::DefaultFiniteDrawDuration);

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject())
		{
			UE_VLOG_LOCATION(DebugOwner, LogVerseFramework, Display, VerseSpatialMath::ToFVector(Position), Thickness.Get(DebugDraw::DefaultThickness), Color, TEXT(""));
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			PointPosition = VerseSpatialMath::ToFVector(Position), 
			bPersistentLines, 
			Color,
			PointThickness = Thickness.Get(DebugDraw::DefaultThickness),
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugPoint(PointPosition, PointThickness, Color, bPersistentLines, Duration, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawArrow(FVVector3 const& Start, FVVector3 const& End, TOptional<double> const& Size, TOptional<color> const& InColor, TOptional<double> const& Thickness, TOptional<Edebug_draw_duration_policy> const& InDrawDurationPolicy, TOptional<double> const& InDuration)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive() || UpdateAndCheckIfBelowRateLimit())
		{
			return;
		}
		
		const Edebug_draw_duration_policy DrawDurationPolicy = InDrawDurationPolicy.Get(DebugDraw::DefaultDrawDurationPolicy);
		const bool bPersistentLines = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = InColor.IsSet() ? ToFColor(InColor.GetValue()) : DebugDraw::DefaultDrawColor;
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? DebugDraw::DefaultSingleFrameDrawDuration : InDuration.Get(DebugDraw::DefaultFiniteDrawDuration);

#if UE_DEBUG_RECORDING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject())
		{
			UE_VLOG_ARROW_MAG(DebugOwner, LogVerseFramework, Display, VerseSpatialMath::ToFVector(Start), VerseSpatialMath::ToFVector(End), Color, Size.Get(25.f), TEXT(""));
		}
#endif // UE_DEBUG_RECORDING_ENABLED

		ExecuteForEachPlayerOnCommit([
			ArrowStart = VerseSpatialMath::ToFVector(Start),
			ArrowEnd = VerseSpatialMath::ToFVector(End),
			ArrowSize = Size.Get(25.f),
			bPersistentLines, 
			Color,
			ArrowThickness = Thickness.Get(DebugDraw::DefaultThickness),
			Duration,
			ChannelID = GetChannelID(),
			InstanceID = GetUniqueID()] (UControllerComponentDebugDraw& DebugDrawComponent)
		{
			DebugDrawComponent.DrawDebugDirectionalArrow(ArrowStart, ArrowEnd, ArrowSize, Color, bPersistentLines, Duration, ArrowThickness, ChannelID, InstanceID);
		});
	}

	void debug_draw::DrawText(string const& InText, FVVector3 const& InPosition, TOptional<color> const& InColor, TOptional<Edebug_draw_duration_policy> const& InDrawDurationPolicy, TOptional<double> const& InDuration, TOptional<double> const& InFontScale, TOptional<bool> const& InDrawDropShadow)
	{
		if (!UControllerComponentDebugDraw::IsDebugDrawActive())
		{
			return;
		}
		const Edebug_draw_duration_policy DrawDurationPolicy = InDrawDurationPolicy.Get(DebugDraw::DefaultDrawDurationPolicy);
		const bool bPersistentText = DrawDurationPolicy == Edebug_draw_duration_policy::Persistent;
		const FColor Color = InColor.IsSet() ? ToFColor(InColor.GetValue()) : DebugDraw::DefaultDrawColor;
		const float Duration = DrawDurationPolicy == Edebug_draw_duration_policy::SingleFrame ? 0.f : InDuration.Get(DebugDraw::DefaultFiniteDrawDuration);

#if UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED
		if (const UObject* DebugOwner = GetDebugOwnerObject())
		{
			UE_VLOG_WORLDTEXT(DebugOwner, LogVerseFramework, Display, VerseSpatialMath::ToFVector(InPosition), Color, TEXT("%s"), *VerseStringToFString(InText));
		}
#endif // UE_DEBUG_RECORDING_ENABLED || UE_DEBUG_RENDERING_ENABLED

		ExecuteForEachPlayerOnCommit([
			Text = VerseStringToFString(InText),
			Position = VerseSpatialMath::ToFVector(InPosition),
			Color,
			Duration,
			bPersistentText,
			bDrawShadow = InDrawDropShadow.Get(false),
			FontScale = InFontScale.Get(1.f),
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
