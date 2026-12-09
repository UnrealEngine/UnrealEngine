// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConcertInsightsStyle.h"

#include "Brushes/SlateBoxBrush.h"
#include "Brushes/SlateImageBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"

LLM_DEFINE_TAG(ProtocolFrontendStyle);

namespace UE::ConcertInsightsVisualizer
{
	TSharedPtr<FSlateStyleSet > FConcertInsightsStyle::StyleSet;

	FName FConcertInsightsStyle::GetStyleSetName()
	{
		return FName(TEXT("FConcertInsightsStyle"));
	}

	void FConcertInsightsStyle::Initialize()
	{
		LLM_SCOPE_BYTAG(ProtocolFrontendStyle);
		// Only register once
		if (StyleSet.IsValid())
		{
			return;
		}

		StyleSet = MakeShared<FSlateStyleSet>(GetStyleSetName());
		StyleSet->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
		StyleSet->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));
		

		FSlateStyleRegistry::RegisterSlateStyle(*StyleSet.Get());
	};

	void FConcertInsightsStyle::Shutdown()
	{
		if (StyleSet.IsValid())
		{
			FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet.Get());
			ensure(StyleSet.IsUnique());
			StyleSet.Reset();
		}
	}

	TSharedPtr<class ISlateStyle> FConcertInsightsStyle::Get()
	{
		return StyleSet;
	}
}

