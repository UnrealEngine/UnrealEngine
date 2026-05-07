// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/IModularFeature.h"
#include "VisualLogger/VisualLoggerDefines.h"

#if UE_DEBUG_RENDERING_ENABLED

#include "Containers/Array.h"
#include "Logging/LogVerbosity.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

class UObject;

/**
 * Sink for the FVisualLogger "immediate-render" runtime mode.
 *
 * When FVisualLogger::IsImmediateRenderEnabled() is true, each shape *LogfImpl forwards its raw shape arguments to every registered sink
 * instead of (or in addition to) building an FVisualLogEntry and dispatching to the FVisualLogDevice fan-out.
 * The sink lives outside Runtime/Engine so the actual UE::DebugDraw::* calls happen in a higher-level module
 * (e.g. RewindDebuggerVLogRuntime) that already knows about the debug-draw pipeline.
 *
 * One method per shape *LogfImpl, each defaulted to no-op so adding new shapes does not break existing sinks.
 * Text (CategorizedLogfImpl), histogram, and event paths have no rendering equivalent and are intentionally omitted.
 *
 * Lifetime: register via IModularFeatures::Get().RegisterModularFeature(IVisualLoggerImmediateRenderSink::GetModularFeatureName(), this)
 * on plugin/module init and call UnregisterModularFeature with the same name on teardown.
 * Implementer owns the storage.
 */
class IVisualLoggerImmediateRenderSink : public IModularFeature
{
public:
	/** Name used to register / query implementations through IModularFeatures. */
	static FName GetModularFeatureName()
	{
		static const FName FeatureName(TEXT("VisualLoggerImmediateRenderSink"));
		return FeatureName;
	}

	virtual ~IVisualLoggerImmediateRenderSink() = default;

	// Thickness / Mag are float on the sink path even though FVisualLogShapeElement quantizes to uint16 for the recorded format.
	// The asymmetry is intentional: the recorded path is binary-stable, but the immediate path has no on-disk format and can carry the full DrawDebugLine-style float precision.
	virtual void DrawSegment(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FVector& /*Start*/, const FVector& /*End*/, const FColor& /*Color*/, float /*Thickness*/)
	{
	}
	virtual void DrawLocation(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FVector& /*Location*/, float /*Thickness*/, const FColor& /*Color*/)
	{
	}
	virtual void DrawSphere(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FVector& /*Center*/, float /*Radius*/, const FColor& /*Color*/, bool /*bWireframe*/)
	{
	}
	virtual void DrawBox(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FBox& /*Box*/, const FMatrix& /*Matrix*/, const FColor& /*Color*/, bool /*bWireframe*/)
	{
	}
	virtual void DrawCone(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FVector& /*Origin*/, const FVector& /*Direction*/, float /*Length*/, float /*Angle*/, const FColor& /*Color*/, bool /*bWireframe*/)
	{
	}
	virtual void DrawCylinder(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FVector& /*Start*/, const FVector& /*End*/, float /*Radius*/, const FColor& /*Color*/, bool /*bWireframe*/)
	{
	}
	virtual void DrawCapsule(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FVector& /*Base*/, float /*HalfHeight*/, float /*Radius*/, const FQuat& /*Rotation*/, const FColor& /*Color*/, bool /*bWireframe*/)
	{
	}
	virtual void DrawPulledConvex(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const TArray<FVector>& /*ConvexPoints*/, float /*MinZ*/, float /*MaxZ*/, const FColor& /*Color*/)
	{
	}
	virtual void DrawMesh(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const TArray<FVector>& /*Vertices*/, const TArray<int32>& /*Indices*/, const FColor& /*Color*/)
	{
	}
	virtual void DrawConvex(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const TArray<FVector>& /*Points*/, const FColor& /*Color*/)
	{
	}
	virtual void DrawArrow(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FVector& /*Start*/, const FVector& /*End*/, const FColor& /*Color*/, float /*Mag*/)
	{
	}
	virtual void DrawDisc(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FVector& /*Center*/, const FVector& /*UpAxis*/, float /*Radius*/, const FColor& /*Color*/, float /*Thickness*/, bool /*bWireframe*/)
	{
	}
	virtual void DrawCoordinateSystem(const UObject* /*Owner*/, const FName& /*Category*/, ELogVerbosity::Type /*Verbosity*/, const FVector& /*AxisLoc*/, const FRotator& /*AxisRot*/, float /*Scale*/, const FColor& /*Color*/, float /*Thickness*/)
	{
	}
};

#endif // UE_DEBUG_RENDERING_ENABLED
