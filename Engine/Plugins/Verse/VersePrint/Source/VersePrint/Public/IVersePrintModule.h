// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"
#include "IVersePrintHandler.h"

#define UE_API VERSEPRINT_API

class IVersePrintModule : public IModuleInterface, public IVersePrintHandler
{
public:
	static UE_API IVersePrintModule& Get();

	virtual void RegisterPrintHandler(IVersePrintHandler* PrintHandler) = 0;
	virtual void UnregisterPrintHandler(IVersePrintHandler* PrintHandler) = 0;
};

#undef UE_API
