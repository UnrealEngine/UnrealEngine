// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
