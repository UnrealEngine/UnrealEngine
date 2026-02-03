// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioWidgetsStyle.h"
#include "Styling/SlateStyleRegistry.h"


namespace UE::Subsonic::Editor
{
	class FSlateStyle final : public FSlateStyleSet
	{
	public:
		FSlateStyle()
			: FSlateStyleSet("SubsonicStyle")
		{
			SetParentStyleName(FAudioWidgetsStyle::Get().GetStyleSetName());

			SetContentRoot(FPaths::EnginePluginsDir() / TEXT("Runtime/Subsonic/Content/Editor/Slate"));
			SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

			static const FVector2D Icon20x20(20.0f, 20.0f);
			static const FVector2D Icon40x40(40.0f, 40.0f);

			static const FVector2D Icon16 = FVector2D(16.0f, 16.0f);
			static const FVector2D Icon64 = FVector2D(64.0f, 64.0f);

			const FVector2D Icon15x11(15.0f, 11.0f);

			// Subsonic Editor
			{
				Set("SubsonicEventCollection.Color", FColor(156, 0, 255));
			}

			FSlateStyleRegistry::RegisterSlateStyle(*this);
		}

		~FSlateStyle()
		{
			FSlateStyleRegistry::UnRegisterSlateStyle(*this);
		}
	};
} // namespace UE::Subsonic::Editor