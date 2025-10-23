// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/GizmoElementBase.h"
#include "CoreTypes.h"
#include "GizmoElementDebugBase.h"
#include "UObject/Object.h"

#include "GizmoElementArrowHeadDebug.generated.h"

class UGizmoElementDebugProvider;
class UGizmoElementGroupBase;
class UGizmoViewContext;

/**
 * 
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementArrowHeadDebug 
	: public UGizmoElementGroupDebug
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UGizmoElementBase> GetSupportedElementClass() const override;
	virtual void DrawHitGeometry(const UGizmoElementBase* InElement, const UGizmoElementDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const override;
	virtual bool UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const override;
};
