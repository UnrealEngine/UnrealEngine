// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Modes/DoodleEditorContext.h"
#include "Templates/SharedPointerFwd.h"
#include "UObject/WeakObjectPtr.h"

class SEditorViewport;
class UWorld;

/**
* Hosts the doodle overlay over a Dataflow construction viewport.
*
* Doodle opens its own overlay on level viewports through FEditorViewportIntegration, which is private to DoodleEditor.
* Implementing the context directly lets the Stroke Field tool put the same overlay on the construction viewport without reaching into that integration.
*/
class FDataflowStrokeFieldDoodleContext : public UE::Doodle::IEditorContext
{
public:
	/**
	* View box the strokes come out of, pinned rather than left to the canvas default.
	*
	* Doodle's brush sizes are expressed in view box space and tuned for this box, so shrinking it to match the normalized view space would turn the medium brush into a sixth of the screen.
	* The drawing is normalized afterwards instead.
	*/
	inline static const FVector2f ViewBoxSize = { 1920.0f, 1080.0f };

	FDataflowStrokeFieldDoodleContext(UWorld* InWorld, TWeakPtr<SEditorViewport> InViewport);

	//~ Begin UE::Doodle::IEditorContext
	virtual UObject* GetProviderScope() const override;
	virtual UE::Doodle::ESizeMode GetSizeMode() const override;
	virtual TOptional<UE::Doodle::FDoodleViewBox> GetViewBox() const override;
	virtual TOptional<FIntPoint> GetCaptureSize() const override;
	virtual bool CaptureImage(TFunctionRef<void(FImageView)> InFunc) const override;
	virtual FString GetDescription() const override;

protected:
	virtual UObject* OnFindContextObject(UClass* InContextObjectClass) const override;
	//~ End UE::Doodle::IEditorContext

private:
	/** Scope the drawings belong to. The construction scene's world, so strokes do not leak across assets. */
	TWeakObjectPtr<UWorld> WorldWeak;

	TWeakPtr<SEditorViewport> ViewportWeak;
};
