// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Fonts/SlateFontInfo.h"
#include "Internationalization/Text.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
/** A bold title above a subdued subtitle. */
class SSectionHeader : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SSectionHeader) {}
		SLATE_ARGUMENT(FText, Title)
		SLATE_ARGUMENT(FText, Subtitle)
		/** Empty shows no tooltip. */
		SLATE_ARGUMENT(FText, SubtitleToolTip)
		SLATE_ARGUMENT(FSlateFontInfo, TitleFont)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
};
}
