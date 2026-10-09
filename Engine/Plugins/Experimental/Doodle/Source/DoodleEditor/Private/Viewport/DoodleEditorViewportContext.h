// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modes/DoodleEditorContext.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewportToolbar/UnrealEdViewportToolbarContext.h"

class SEditorViewport;

namespace UE::Doodle
{

/** Hosts an editor overlay in a viewport, exposing the viewport's toolbar context as a context object */
class FViewportContext : public IEditorContext
{
public:
	explicit FViewportContext(UUnrealEdViewportToolbarContext* InToolbarContext);

	//~ Begin IEditorContext
	virtual UObject* GetProviderScope() const override;
	virtual ESizeMode GetSizeMode() const override;
	virtual FString GetDescription() const override;
	//~ End IEditorContext

protected:
	//~ Begin IEditorContext
	virtual UObject* OnFindContextObject(UClass* InContextObjectClass) const override;
	//~ End IEditorContext

private:
	/** The viewport toolbar context this context wraps, kept alive with the overlay */
	TStrongObjectPtr<UUnrealEdViewportToolbarContext> ViewportToolbarContext;

	/** The viewport the overlay is in */
	TWeakPtr<const SEditorViewport> ViewportWeak;
};

} // UE::Doodle
