// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Export/ExportListener.h"

#include "AssetExportTask.h"
#include "Exporters/Exporter.h"
#include "Misc/Paths.h"

namespace UE::AssetProvenanceEditorWorkflows::ExportListenerDetail
{
static FExportedAsset MakeExportedAsset(const UAssetExportTask& InTask, uint64 InExportId, bool bInIsNested)
{
	UObject* const Object = InTask.Object.Get();
	const FString Extension = FPaths::GetExtension(InTask.Filename);
	// Scripted exports may leave the exporter to the engine, which picks it by the file's extension.
	const bool bFindExporter = !InTask.Exporter && Object;
	const UExporter* const Exporter = bFindExporter ? UExporter::FindExporter(Object, *Extension) : InTask.Exporter.Get();
	const bool bExportsSeveralFiles = Exporter && Object && Exporter->GetFileCount(Object) > 1;

	return FExportedAsset{
		.ExportId = InExportId,
		.Object = Object,
		.Filename = InTask.Filename,
		.bExportsSeveralFiles = bExportsSeveralFiles,
		.bAutomated = InTask.bAutomated,
		.bIsNested = bInIsNested
	};
}
}

namespace UE::AssetProvenanceEditorWorkflows
{
FExportListener::FExportListener()
{
	UExporter::OnPreAssetExportTask.AddRaw(this, &FExportListener::OnPreAssetExportTask);
	UExporter::OnPostAssetExportTask.AddRaw(this, &FExportListener::OnPostAssetExportTask);
}

FExportListener::~FExportListener()
{
	UExporter::OnPreAssetExportTask.RemoveAll(this);
	UExporter::OnPostAssetExportTask.RemoveAll(this);
}

void FExportListener::OnPreAssetExportTask(const UAssetExportTask& InTask)
{
	const bool bIsNested = !PendingExports.IsEmpty();
	const FExportedAsset Asset = ExportListenerDetail::MakeExportedAsset(InTask, NextExportId++, bIsNested);
	PendingExports.Add(FPendingExport{ .Task = &InTask, .Asset = Asset });

	OnAssetExportStartingDelegate.Broadcast(Asset);
}

void FExportListener::OnPostAssetExportTask(const UAssetExportTask& InTask, bool bInSuccess)
{
	if (PendingExports.IsEmpty() || PendingExports.Last().Task != &InTask)
	{
		return;
	}

	const FPendingExport PendingExport = PendingExports.Pop();
	OnAssetExportEndedDelegate.Broadcast(PendingExport.Asset, bInSuccess);
}
}
