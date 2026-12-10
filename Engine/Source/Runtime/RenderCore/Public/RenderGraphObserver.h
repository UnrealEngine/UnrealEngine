// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RenderGraphDefinitions.h"

class FRDGBuilder;
class FRDGPass;

// For debugging purposes
class IRDGObserver
{
public:
	virtual ~IRDGObserver() = default;

	/** Pass was just added to the graph. Passes the observer adds here aren't observed. */
	virtual void OnPassAdded(FRDGBuilder& GraphBuilder, const FRDGPass& Pass) = 0;
};
