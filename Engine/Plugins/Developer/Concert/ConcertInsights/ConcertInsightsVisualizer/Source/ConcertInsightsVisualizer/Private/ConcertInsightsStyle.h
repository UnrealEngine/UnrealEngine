// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/ISlateStyle.h"
#include "Styling/SlateStyle.h"

namespace UE::ConcertInsightsVisualizer
{
	class FConcertInsightsStyle
	{
	public:
	
		static void Initialize();
		static void Shutdown();

		static TSharedPtr<class ISlateStyle> Get();
		static FName GetStyleSetName();
	
	private:
	
		static TSharedPtr<FSlateStyleSet> StyleSet;
	};
}