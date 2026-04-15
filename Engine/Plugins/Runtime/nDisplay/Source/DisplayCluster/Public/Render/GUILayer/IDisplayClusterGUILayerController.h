// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RHIFwd.h"
#include "Math/MathFwd.h"


/**
 * GUI controller interface
 * 
 * Represents a mediator that controls how Slate/UMG output is rendered
 * to the backbuffer. It also provides access to the texture containing
 * the GUI (the so-called GUI layer).
 */
class IDisplayClusterGUILayerController
{
public:
	virtual ~IDisplayClusterGUILayerController() = default;

public:

	/** Returns true if GUI controller is enabled during current session */
	virtual bool IsEnabled() const = 0;

	UE_DEPRECATED(5.8, "This function is deprecated. Use IsEnabled. ")
	virtual bool IsActiveThisFrame() const
	{
		return IsEnabled();
	}

	/** Returns current GUI layer texture size */
	virtual FIntPoint GetGuiLayerTextureSize() = 0;

	/** Returns current GUI layer texture if available, otherwise invalid reference */
	virtual FTextureRHIRef GetGuiLayerTexture_RenderThread() = 0;
};
