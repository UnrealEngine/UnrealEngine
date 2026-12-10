// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "HAL/Platform.h"     // for UE_BUILD_SHIPPING/UE_BUILD_TEST used by CHAOS_DEBUG_DRAW
#include "Chaos/Declares.h"   // for CHAOS_DEBUG_DRAW

#if CHAOS_DEBUG_DRAW

#include "Chaos/ChaosDebugDrawInterface.h"
#include "Engine/EngineTypes.h"  // ESceneDepthPriorityGroup, SDPG_MAX

class FPrimitiveDrawInterface;
class FCanvas;
class FSceneView;

namespace Chaos
{
	/** Editor-side adapter wrapping FPrimitiveDrawInterface (primitives) and FCanvas+FSceneView (text). */
	class FDeformableDebugDrawPDI : public Chaos::IDebugDrawInterface
	{
	public:
		CHAOSDEFORMABLE_API explicit FDeformableDebugDrawPDI(FPrimitiveDrawInterface* InPDI = nullptr, FCanvas* InCanvas = nullptr, const FSceneView* InSceneView = nullptr);

		// State management
		virtual void SetColor(const FLinearColor& InColor) override;
		virtual void SetPointSize(float Size) override;
		virtual void SetLineWidth(double Width) override;
		virtual void SetWireframe(bool bInWireframe) override;
		virtual void SetShaded(bool bInShaded) override;
		virtual void SetTranslucent(bool bInShadedTranslucent) override;
		virtual void SetForegroundPriority() override;
		virtual void SetWorldPriority() override;
		virtual void ResetAllState() override;
		// FPrimitiveDrawInterface has no point reservation.
		virtual void ReservePoints(int32 /*NumAdditionalPoints*/) override {}

		// Draw methods
		virtual void DrawPoint(const FVector& Position) const override;
		virtual void DrawLine(const FVector& Start, const FVector& End) const override;
		virtual void DrawText3d(const FString& String, const FVector& Location) const override;
		virtual void DrawBox(const FVector& Extents, const FQuat& Rotation, const FVector& Center, double UniformScale) const override;
		virtual void DrawSphere(const FVector& Center, double Radius) const override;
		virtual void DrawCapsule(const FVector& Center, const double& Radius, const double& HalfHeight, const FVector& XAxis, const FVector& YAxis, const FVector& ZAxis) const override;
		virtual void DrawMesh(const IDebugDrawMesh& Mesh) const override;

	private:
		FPrimitiveDrawInterface* PDI;
		FCanvas* Canvas;
		const FSceneView* SceneView;
		FLinearColor CurrentColor = FLinearColor::White;
		float CurrentPointSize = 1.f;
		double CurrentLineWidth = 1.0;
		ESceneDepthPriorityGroup CurrentDepthPriority = SDPG_MAX;
	};
} // namespace Chaos

#endif // CHAOS_DEBUG_DRAW
