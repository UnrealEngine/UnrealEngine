// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"
#include "Modules/ModuleInterface.h"

/** Log category for this module. */
DECLARE_LOG_CATEGORY_EXTERN(LogImgMediaEditor, Log, All);


/**
* Interface for the ImgMediaEditor module.
*/
class IImgMediaEditorModule
	: public IModuleInterface
{
};
