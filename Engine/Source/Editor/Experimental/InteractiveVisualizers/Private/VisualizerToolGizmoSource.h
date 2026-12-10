// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorGizmos/EditorTransformGizmoSource.h"
#include "EditorGizmos/EditorTransformGizmoUtil.h"
#include "EditorGizmos/TransformGizmoInterfaces.h"
#include "InteractiveGizmo.h"
#include "UObject/Object.h"

#include "VisualizerToolGizmoSource.generated.h"

/**
 * Configures UTransformGizmo, the current editor gizmo, from the sub-element set a visualizer selection asks for.
 * Draws a single transform mode at a time.
 */
UCLASS(Transient, MinimalAPI)
class UVisualizerToolGizmoSource : public UEditorTransformGizmoSource
{
	GENERATED_BODY()

public:
	void SetContext(const UEditorTransformGizmoContextObject* InContext)
	{
		WeakContext = InContext;
	}

	void SetGizmoSubElements(ETransformGizmoSubElements InSubElements)
	{
		SubElements = InSubElements;
	}

	/** The source owns this set: the tool writes it every update and reads it back to decide visibility. */
	ETransformGizmoSubElements GetGizmoSubElements() const
	{
		return SubElements;
	}

	void SetVisible(bool bInVisible)
	{
		bVisible = bInVisible;
	}

	/** ITransformGizmoSource Interface */
	virtual EGizmoTransformMode GetGizmoMode() const override;
	virtual EAxisList::Type GetGizmoAxisToDraw(EGizmoTransformMode InGizmoMode) const override;
	virtual EToolContextCoordinateSystem GetGizmoCoordSystemSpace() const override;
	virtual bool GetVisible(const EViewportContext InViewportContext) const override;
	virtual bool CanInteract(const EViewportContext InViewportContext) const override;

private:

	bool IsViewportInGameView(EViewportContext InViewportContext) const;

	ETransformGizmoSubElements SubElements = ETransformGizmoSubElements::FullTranslateRotateScale;

	bool bVisible = false;
};
