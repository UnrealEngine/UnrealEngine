// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "DragToolInteraction.h"

#include "MarqueeSelectInteraction.generated.h"

class FCanvas;
class FEditorViewportClient;
class FSceneView;
class UModel;

/**
 * Base class for tools that use a marquee selection behavior
 */
UCLASS(MinimalAPI, Transient)
class UMarqueeSelectInteraction : public UDragToolInteraction
{
	GENERATED_BODY()

public:
	UMarqueeSelectInteraction();

	virtual void Render(const FSceneView* View, FCanvas* Canvas, EViewInteractionState InteractionState) override;
	
protected:

	/**
	 * @return Whether selection should only include items completely contained by the box.  
	 */
	bool IsWindowSelection() const;

	TWeakObjectPtr<UViewportClickDragBehavior> ClickDragInputBehavior;
};
