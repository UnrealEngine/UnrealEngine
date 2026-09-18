// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/WeakObjectPtr.h"
#include "Widgets/DoodleEditorCanvasContext.h"

class UUnrealEdViewportToolbarContext;

namespace UE::Doodle
{

/** Hosts an editor canvas in a viewport, resolving everything through the viewport's toolbar context */
class FViewportCanvasContext : public IEditorCanvasContext
{
public:
	explicit FViewportCanvasContext(UUnrealEdViewportToolbarContext* InToolbarContext);

	//~ Begin IEditorCanvasContext
	virtual UObject* GetProviderScope() const override;
	virtual UObject* FindContextObject(UClass* InContextObjectClass) const override;
	//~ End IEditorCanvasContext

private:
	/** The viewport toolbar that this context wraps */
	TWeakObjectPtr<UUnrealEdViewportToolbarContext> ViewportToolbarContextWeak;
};

} // UE::Doodle
