// Copyright Epic Games, Inc. All Rights Reserved.

#include "LocalizationServiceEditorTick.h"

namespace
{
	FSimpleDelegate GLocalizationServiceTickHandler;
}

void SetLocalizationServiceTickHandler(const FSimpleDelegate& InHandler)
{
	GLocalizationServiceTickHandler = InHandler;
}

void TickLocalizationService()
{
	GLocalizationServiceTickHandler.ExecuteIfBound();
}
