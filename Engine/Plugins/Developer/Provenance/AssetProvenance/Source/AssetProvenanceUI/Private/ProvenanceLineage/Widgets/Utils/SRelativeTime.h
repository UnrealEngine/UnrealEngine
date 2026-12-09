// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/DateTime.h"
#include "Misc/Optional.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
/** Shows how long ago a time was, e.g. "5m ago", with the absolute local time as tooltip. Shows "n/a" without a time. */
class SRelativeTime : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SRelativeTime) {}
		SLATE_ARGUMENT(TOptional<FDateTime>, TimeUtc)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	TOptional<FDateTime> TimeUtc;

	FText GetRelativeText() const;
};
}
