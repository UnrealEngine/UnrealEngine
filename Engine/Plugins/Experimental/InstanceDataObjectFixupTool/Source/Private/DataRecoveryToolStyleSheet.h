// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyleRegistry.h"

#define LOCTEXT_NAMESPACE "DataRecoveryToolModule"

namespace UE::DataRecoveryTool::StyleSheet
{
	namespace Dialog
	{
		const FName DataRecoveryToolDialogName = FName("LoosePropertyFixup");
	}

	namespace Tab
	{
		const FName DataRecoveryToolTabName = FName("DataRecoveryTool");
		const FName Icon = FName("Icons.Convert");
		const FText DisplayName = LOCTEXT("DataRecoveryToolTabTitle", "Data Recovery");
	}

	namespace Padding
	{
		constexpr float None = 0.f;
		constexpr float Small = 4.f;
		constexpr float Normal = 8.f;
		constexpr float Big = 12.f;
	}

	namespace Button
	{
		const FName Simple = FName("SimpleButton");
	}

	namespace Splitter
	{
		constexpr float MinSize = 290.f;
	}

	namespace Mappings::Column
	{
		const FName SourceProperty("SourceProperty");
		const FName ArrowIcon("ArrowIcon");
		const FName DestinationProperty("DestinationProperty");
		const FName Alert("Alert");
	}

	inline const FSlateBrush* GetOpenExternalImage()
	{
		if (const ISlateStyle* RevisionControlStyle = FSlateStyleRegistry::FindSlateStyle("DefaultRevisionControlStyle"))
		{
			return RevisionControlStyle->GetBrush("RevisionControl.ConflictResolution.OpenExternal");
		}
		return FAppStyle::Get().GetBrush("Icons.CircleArrowUp");
	}
}

#undef LOCTEXT_NAMESPACE