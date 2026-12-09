// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Input/Reply.h"
#include "ProvenanceLineage/ViewModels/LineageManifestItem.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::AssetProvenanceUI
{
class FProvenanceLineageViewModel;
class FProvenanceNavigationViewModel;

/**
 * One manifest of the lineage. Expanding it lists the manifest's actions. Right-clicking its header offers to copy a
 * summary of the actions of this manifest or of the whole lineage.
 */
class SLineageManifest : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SLineageManifest)
		: _InitiallyExpanded(false)
		{}
		/** Whether the manifest starts expanded. */
		SLATE_ARGUMENT(bool, InitiallyExpanded)
		/** Every manifest of the lineage the manifest belongs to, newest first. Null removes its entry from the copy menu. */
		SLATE_ARGUMENT(TSharedPtr<const TArray<FLineageManifestItem>>, Lineage)
	SLATE_END_ARGS()

	/** @param InManifest Read during construction only. */
	void Construct(
		const FArguments& InArgs,
		const FLineageManifestItem& InManifest,
		const TSharedRef<FProvenanceLineageViewModel>& InViewModel,
		const TSharedRef<FProvenanceNavigationViewModel>& InNavigationViewModel
		);

private:

	TSharedPtr<FProvenanceLineageViewModel> ViewModel;

	TSharedPtr<FProvenanceNavigationViewModel> NavigationViewModel;

	/** MakeManifestActionsSummary of this manifest. */
	FString ManifestActionsSummary;

	TSharedPtr<const TArray<FLineageManifestItem>> Lineage;

	TSharedRef<SWidget> MakeHeader(const FLineageManifestItem& Manifest);
	TSharedRef<SWidget> MakeBody(const FLineageManifestItem& Manifest) const;

	FReply OnHeaderMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);
};
}
