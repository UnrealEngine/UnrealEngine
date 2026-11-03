// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

namespace UE::Doodle
{

class FDoodleModule : public IModuleInterface
{
public:
	//~ Begin IModuleInterface
	virtual void ShutdownModule() override;
	//~ End IModuleInterface
};

} // UE::Doodle
