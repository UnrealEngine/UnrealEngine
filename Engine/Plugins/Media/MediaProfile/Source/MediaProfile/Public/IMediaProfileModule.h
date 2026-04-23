// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class IMediaProfileManager;

/** Public interface for MediaProfileModule */
class IMediaProfileModule : public IModuleInterface
{
public:
	/** Gets the global media profile manager */
	virtual IMediaProfileManager& GetProfileManager() = 0;
};
