// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/GizmoElementBase.h"
#include "CoreTypes.h"
#include "EditorGizmos/EditorTRSGizmo.h"
#include "UObject/Object.h"

#include "GizmoElementDebugProvider.generated.h"

class UGizmoElementDebugBase;

/**
 * Provides various Debug functionality for Gizmo Elements
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementDebugProvider
	: public UObject
{
	GENERATED_BODY()

	friend class UGizmoElementDebugBase;

public:
	void Setup();

	void Draw(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FGizmoDebugSettings& InSettings) const;

	void DrawHitGeometry(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const;

private:
	bool GetDebugObjectForElement(const UGizmoElementBase* InElement, TObjectPtr<const UGizmoElementDebugBase>& OutDebugObject) const;

private:
	UPROPERTY()
	mutable TMap<TSubclassOf<UGizmoElementBase>, TObjectPtr<const UGizmoElementDebugBase>> ElementDebugObjects;

	static constexpr float HitGeometryOpacity = 0.15f;
};
