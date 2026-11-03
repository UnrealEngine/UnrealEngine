// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Styling/SlateStyle.h"

namespace UE::AnimGenOffline
{
	class FAnimGenOfflineStyle final : public FSlateStyleSet
	{
	public:
		FAnimGenOfflineStyle();
		virtual ~FAnimGenOfflineStyle() override;

		// Exported so other plugins in the AnimGenOffline family can reuse its icons.
		static ANIMGENOFFLINE_API FAnimGenOfflineStyle& Get();
	};
} // namespace UE::AnimGenOffline
