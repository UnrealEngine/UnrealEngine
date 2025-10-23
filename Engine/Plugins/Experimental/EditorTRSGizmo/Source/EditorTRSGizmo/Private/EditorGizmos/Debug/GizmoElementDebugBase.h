// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/GizmoElementBase.h"
#include "CoreTypes.h"
#include "UObject/Object.h"

#include "GizmoElementDebugBase.generated.h"

class UGizmoElementDebugProvider;
class UGizmoElementGroupBase;
class UGizmoViewContext;

/**
 * This Debug object provides various Debug information for a UGizmoElementBase, as specified by GetSupportedElementClass,
 */
UCLASS(Transient, Abstract, MinimalAPI)
class UGizmoElementDebugBase : public UObject
{
	GENERATED_BODY()

public:
	UGizmoElementDebugBase();

	/** The supported UGizmoElementBase-derived Class. */
	virtual TSubclassOf<UGizmoElementBase> GetSupportedElementClass() const PURE_VIRTUAL(UGizmoElementDebugBase::GetSupportedElementClass, return { };);

	virtual void DrawHitGeometry(const UGizmoElementBase* InElement, const UGizmoElementDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const PURE_VIRTUAL(UGizmoElementDebugBase::DrawHitGeometry, { });

	virtual bool UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const;

protected:
	/** Returns the color for the element, based on its current state. */
	virtual FLinearColor GetElementColor(const UGizmoElementBase* InElement) const;

	TObjectPtr<const UMaterialInterface> GetMaterial() const;

private:
	UPROPERTY()
	TObjectPtr<UMaterialInterface> Material;
};

/**
 * 
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementGroupDebug 
	: public UGizmoElementDebugBase
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<UGizmoElementBase> GetSupportedElementClass() const override;
	virtual void DrawHitGeometry(const UGizmoElementBase* InElement, const UGizmoElementDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const override;
	virtual bool UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const override;

protected:
	virtual bool UpdateRenderStateInternal(const UGizmoElementGroupBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const;
};
