// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Experimental/BuildServerInterface.h"
#include "Framework/SlateDelegates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class FBuildDownloadSpaceEstimator;
class STextBlock;
class SVerticalBox;

/** One build listed in the download preview. */
struct FBuildDownloadPreviewRow
{
	/** "Group - Artifact" */
	FText Title;
	FText PartsText;
	FText DestinationText;
	/** Path whose volume the download lands on. Empty if it couldn't be resolved. */
	FString DestinationPath;
	/** Oplogs are not sized or checked against free space; their storage is deduplicated. */
	bool bIsOplog = false;
	/** False when the artifact is no longer in its build group, so its size can't be estimated. */
	bool bIsAvailable = true;

	FString Namespace;
	FString Bucket;
	FCbObjectId BuildId;
	TArray<FString> PartNames;

	/** Removes the row from the download queue. Unset for rows that come from the selection and are not queued. */
	TFunction<void()> RemoveFromQueue;
};

/** Returns the rows to show, queued ones first. Called again whenever the preview refreshes. */
DECLARE_DELEGATE_RetVal(TArray<FBuildDownloadPreviewRow>, FOnGatherDownloadPreviewRows)

/**
 * Lists the builds a download will fetch with their parts, destination and estimated size, and compares the
 * expected size against the free space of each destination volume. Sizes are requested asynchronously and the
 * list refreshes as they arrive.
 */
class SBuildDownloadPreview : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SBuildDownloadPreview)
		: _CanRemoveRows(true)
		, _BrowseVisibility(EVisibility::Visible)
	{}
		SLATE_ARGUMENT(TSharedPtr<FBuildDownloadSpaceEstimator>, SpaceEstimator)
		SLATE_ARGUMENT(TSharedPtr<UE::Zen::Build::FBuildServiceInstance>, BuildServiceInstance)
		SLATE_EVENT(FOnGatherDownloadPreviewRows, OnGatherRows)

		/** False while the queue is being downloaded and can no longer be edited. */
		SLATE_ATTRIBUTE(bool, CanRemoveRows)

		SLATE_ATTRIBUTE(FText, DestinationHintText)
		SLATE_ATTRIBUTE(FText, DestinationText)
		SLATE_EVENT(FOnTextCommitted, OnDestinationCommitted)
		SLATE_ATTRIBUTE(EVisibility, BrowseVisibility)
		SLATE_EVENT(FSimpleDelegate, OnBrowse)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Rebuilds the list from OnGatherRows. */
	void Refresh();

private:
	TSharedPtr<FBuildDownloadSpaceEstimator> SpaceEstimator;
	TSharedPtr<UE::Zen::Build::FBuildServiceInstance> BuildServiceInstance;
	FOnGatherDownloadPreviewRows OnGatherRows;
	TAttribute<bool> CanRemoveRows;

	TSharedPtr<STextBlock> SummaryText;
	TSharedPtr<SVerticalBox> RowList;
	TSharedPtr<SVerticalBox> SpaceBox;

	// Builds whose size has been requested from the service, and those where the request failed
	TSet<FCbObjectId> RequestedSizes;
	TSet<FCbObjectId> FailedSizes;
};
