// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/GizmoElementBase.h"
#include "CoreTypes.h"
#include "EditorGizmos/EditorTRSGizmo.h"
#include "GizmoDebugBase.h"
#include "UObject/Object.h"

#include "GizmoDebugProvider.generated.h"

class UGizmoDebugBase;

/**
 * Provides various Debug functionality for Gizmo Elements & Gizmos
 */
UCLASS(Transient, MinimalAPI)
class UGizmoDebugProvider
	: public UObject
{
	GENERATED_BODY()

	friend class UGizmoDebugBase;

public:
	void Setup();

	void Draw(const FGizmoDebugObjectVariant& InObject, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FGizmoDebugSettings& InSettings) const;
	void DrawCanvas(const FGizmoDebugObjectVariant& InObject, FCanvas* InCanvas, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FGizmoDebugSettings& InSettings) const;
	void DrawHitGeometry(const FGizmoDebugObjectVariant& InObject, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor = FLinearColor::Yellow.CopyWithNewOpacity(0.5f)) const;

private:
	TSubclassOf<UObject> GetDebugObjectSuperClass(const FGizmoDebugObjectVariant& InObject) const;
	TSubclassOf<UObject> GetDebugObjectClass(const FGizmoDebugObjectVariant& InObject) const;
	bool GetDebugObjectFor(const FGizmoDebugObjectVariant& InObject, TObjectPtr<const UGizmoDebugBase>& OutDebugObject) const;

private:
	UPROPERTY()
	mutable TMap<TSubclassOf<UObject>, TObjectPtr<const UGizmoDebugBase>> DebugObjects;

	static constexpr float HitGeometryOpacity = 0.15f;
};
