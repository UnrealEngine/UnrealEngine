// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

struct FSlateBrush;

namespace UE::Subsonic::Editor
{
	// Bordered container for one event: a header row above the event's action list. Presentational
	// only -- the owning editor supplies the header and body content and the selection state.
	class SSubsonicEventCard : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicEventCard) { }
			SLATE_NAMED_SLOT(FArguments, HeaderContent)
			SLATE_NAMED_SLOT(FArguments, BodyContent)
			SLATE_ATTRIBUTE(bool, IsSelected)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		const FSlateBrush* GetCardBrush() const;
		const FSlateBrush* GetHeaderBrush() const;

		TAttribute<bool> IsSelected;
	};
} // namespace UE::Subsonic::Editor
