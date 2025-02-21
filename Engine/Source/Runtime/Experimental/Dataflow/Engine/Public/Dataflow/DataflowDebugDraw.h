// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

#include "Dataflow/DataflowDebugDrawInterface.h"
#include "DebugRenderSceneProxy.h"
#include "Engine/EngineTypes.h"
#include "Math/Color.h"

#include "DataflowDebugDraw.generated.h"

class FDataflowDebugDraw : public IDataflowDebugDrawInterface
{
public:

	DATAFLOWENGINE_API FDataflowDebugDraw(class FDataflowDebugRenderSceneProxy* DebugRenderSceneProxy);

	virtual ~FDataflowDebugDraw() = default;

private:

	virtual void SetColor(const FLinearColor& InColor) override;
	virtual void SetLineWidth(double Width) override;
	virtual void SetWireframe(bool bInWireframe) override;
	virtual void SetShaded(bool bInShaded) override;
	virtual void SetTranslucent(bool bInShadedTranslucent) override;
	virtual void SetForegroundPriority() override;
	virtual void SetWorldPriority() override;
	virtual void ResetAllState() override;

	virtual void DrawLine(const FVector& Start, const FVector& End) const override;
	virtual void DrawMesh(const IDebugDrawMesh& Mesh) const override;

	virtual void DrawBox(const FVector& Extents, const FQuat& Rotation, const FVector& Center, double UniformScale) const override;
	virtual void DrawSphere(const FVector& Center, double Radius) const override;

	class FDataflowDebugRenderSceneProxy* DebugRenderSceneProxy = nullptr;

	FLinearColor Color = FLinearColor::White;
	double LineWidth = 1.0;
	bool bWireframe = true;
	bool bShaded = false;
	bool bTranslucent = false;
	ESceneDepthPriorityGroup PriorityGroup = SDPG_World;

	FLinearColor ColorWithTranslucency = FLinearColor::White;
	FDebugRenderSceneProxy::EDrawType DrawType = FDebugRenderSceneProxy::EDrawType::Invalid;
};

UENUM(BlueprintType)
enum class EDataflowDebugDrawRenderType : uint8
{
	Wireframe UMETA(DisplayName = "Wireframe"),
	Shaded UMETA(DisplayName = "Shaded"),
};

