// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
struct FLineageActionItem;

/** One action of a manifest: title, subtitle and detail on the left, its time on the right. */
class SLineageAction : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SLineageAction) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const FLineageActionItem& InAction);
};
}
