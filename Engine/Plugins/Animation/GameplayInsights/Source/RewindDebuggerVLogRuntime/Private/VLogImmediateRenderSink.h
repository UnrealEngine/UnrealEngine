// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VisualLogger/VisualLoggerDefines.h"

#if UE_DEBUG_RENDERING_ENABLED

#include "VisualLogger/VisualLoggerImmediateRenderSink.h"

namespace UE::RewindDebugger::VLog
{

/**
 * Concrete IVisualLoggerImmediateRenderSink that forwards FVisualLogger shape macros to UE::DebugDraw - the post-tonemap,
 * lock-free shader pipeline shipped with the GameplayInsights plugin.
 *
 * Lives in the RewindDebuggerVLogRuntime module so it loads in standalone game builds (Type=Runtime, Default load phase).
 * Without this module the FVisualLogger immediate-render runtime mode has no sink registered and fires no shapes;
 * with it loaded, shape macros render via UE::DebugDraw in any target that compiles UE_VLOG_*.
 *
 * Registration is handled by FRewindDebuggerVLogRuntimeModule::StartupModule via IModularFeatures::Get().RegisterModularFeature and reversed in ShutdownModule.
 */
class FVLogImmediateRenderSink final : public IVisualLoggerImmediateRenderSink
{
public:
	virtual void DrawSegment(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& Start, const FVector& End, const FColor& Color, float Thickness) override;
	virtual void DrawLocation(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& Location, float Thickness, const FColor& Color) override;
	virtual void DrawSphere(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& Center, float Radius, const FColor& Color, bool bWireframe) override;
	virtual void DrawBox(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FBox& Box, const FMatrix& Matrix, const FColor& Color, bool bWireframe) override;
	virtual void DrawCone(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& Origin, const FVector& Direction, float Length, float Angle, const FColor& Color, bool bWireframe) override;
	virtual void DrawCylinder(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& Start, const FVector& End, float Radius, const FColor& Color, bool bWireframe) override;
	virtual void DrawCapsule(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& Base, float HalfHeight, float Radius, const FQuat& Rotation, const FColor& Color, bool bWireframe) override;
	virtual void DrawPulledConvex(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const TArray<FVector>& ConvexPoints, float MinZ, float MaxZ, const FColor& Color) override;
	virtual void DrawMesh(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const TArray<FVector>& Vertices, const TArray<int32>& Indices, const FColor& Color) override;
	virtual void DrawConvex(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const TArray<FVector>& Points, const FColor& Color) override;
	virtual void DrawArrow(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& Start, const FVector& End, const FColor& Color, float Mag) override;
	virtual void DrawDisc(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& Center, const FVector& UpAxis, float Radius, const FColor& Color, float Thickness, bool bWireframe) override;
	virtual void DrawCoordinateSystem(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& AxisLoc, const FRotator& AxisRot, float Scale, const FColor& Color, float Thickness) override;
	virtual void DrawLabel(const UObject* Owner, const FName& Category, ELogVerbosity::Type Verbosity, const FVector& WorldLocation, FStringView Description, const FColor& Color) override;
};

} // UE::RewindDebugger::VLog

#endif // UE_DEBUG_RENDERING_ENABLED
