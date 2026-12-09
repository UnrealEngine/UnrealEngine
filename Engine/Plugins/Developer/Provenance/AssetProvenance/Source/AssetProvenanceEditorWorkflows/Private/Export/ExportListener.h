// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Export/Data/ExportedAsset.h"
#include "Templates/UnrealTemplate.h"

class UAssetExportTask;

namespace UE::AssetProvenanceEditorWorkflows
{
/** Reports every export task, along with the asset it exports and the file it exports to. */
class FExportListener : public FNoncopyable
{
public:

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnAssetExportStarting, const FExportedAsset& /*Asset*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAssetExportEnded, const FExportedAsset& /*Asset*/, bool /*bSucceeded*/);

	FExportListener();
	~FExportListener();

	/** Broadcast before an export task runs. Followed by OnAssetExportEnded with the same FExportedAsset. */
	FOnAssetExportStarting& OnAssetExportStarting() { return OnAssetExportStartingDelegate; }

	/**
	 * Broadcast when an export task returns. A task can succeed without writing its file, e.g. when the exporter was cancelled or
	 * the file was already identical, and can fail after it partly wrote its file.
	 */
	FOnAssetExportEnded& OnAssetExportEnded() { return OnAssetExportEndedDelegate; }

private:

	/** An export task that is running, and what it exports. */
	struct FPendingExport
	{
		const UAssetExportTask* Task = nullptr;
		FExportedAsset Asset;
	};

	/** A stack, because an exporter may run export tasks of its own. */
	TArray<FPendingExport> PendingExports;

	/** The FExportedAsset::ExportId of the next export task. */
	uint64 NextExportId = 0;

	/** Broadcast before an export task runs. */
	FOnAssetExportStarting OnAssetExportStartingDelegate;

	/** Broadcast when an export task returns. */
	FOnAssetExportEnded OnAssetExportEndedDelegate;

	void OnPreAssetExportTask(const UAssetExportTask& InTask);
	void OnPostAssetExportTask(const UAssetExportTask& InTask, bool bInSuccess);
};
}
