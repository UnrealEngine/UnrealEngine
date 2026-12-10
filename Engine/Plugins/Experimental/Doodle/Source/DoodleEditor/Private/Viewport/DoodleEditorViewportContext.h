// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "Modes/DoodleEditorContext.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

class FSceneViewport;
class SEditorViewport;

namespace UE::Doodle
{

/** Hosts an editor overlay in a viewport, exposing the viewport's toolbar context as a context object */
class FViewportContext : public IEditorContext
{
public:
	explicit FViewportContext(UUnrealEdViewportToolbarContext* InToolbarContext);

	/** Scopes the overlay's drawings by the given object rather than by the world of the viewport */
	FViewportContext(UUnrealEdViewportToolbarContext* InToolbarContext, UObject* InProviderScope);

	//~ Begin IEditorContext
	virtual UObject* GetProviderScope() const override;
	virtual ESizeMode GetSizeMode() const override;
	virtual TOptional<FIntPoint> GetCaptureSize() const override;
	virtual bool CaptureImage(TFunctionRef<void(FImageView)> InFunc) const override;
	virtual bool VisitCoveredObjects(TConstArrayView<FPixelMask> InMasks, TFunctionRef<void(int32, const FEditorContextCoveredObject&)> InFunc) const override;
	virtual FString GetDescription() const override;
	//~ End IEditorContext

protected:
	//~ Begin IEditorContext
	virtual UObject* OnFindContextObject(UClass* InContextObjectClass) const override;
	//~ End IEditorContext

private:
	/** Returns the scene viewport of the viewport the overlay is in, or null */
	TSharedPtr<FSceneViewport> GetSceneViewport() const;

	/** The viewport toolbar context this context wraps, kept alive with the overlay */
	TStrongObjectPtr<UUnrealEdViewportToolbarContext> ViewportToolbarContext;

	/** The viewport the overlay is in */
	TWeakPtr<SEditorViewport> ViewportWeak;

	/** The object that scopes the drawings, when it is not the world of the viewport. Once set, the world is never the scope, even after the object is gone. */
	TOptional<TWeakObjectPtr<UObject>> ProviderScopeOverride;
};

} // UE::Doodle
