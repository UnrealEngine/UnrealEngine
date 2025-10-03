// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/ResimConsoleVariables.h"
#include "HAL/IConsoleManager.h"

namespace Chaos
{
	namespace ResimConsoleVars
	{
		bool bIsBubbleResimEnabled = false;
		static FAutoConsoleVariableRef CVarIsBubbleResimEnabled(
			TEXT("p.Chaos.BubbleResim.Enable"),
			bIsBubbleResimEnabled,
			TEXT("If true bubble resim is enabled, otherwise a resim causes the whole world to resimulate, not just bubbles around server corrected particles"));
	}
}