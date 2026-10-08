// Copyright Epic Games, Inc. All Rights Reserved.

#include "MountInspectorCommands.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MountInspectorLog.h"
#include "MountInspectorModel.h"
#include "MountInspectorModule.h"

namespace UE::MountInspector::Private
{

FString GetFileStateText(const FMountInspectorContainer& Container, EMountInspectorFileType FileType)
{
	const TOptional<FMountInspectorFileEntry>& File = Container.GetFile(FileType);
	return File.IsSet() ? FString(LexToString(File->State)) : FString(TEXT("None"));
}

FString GetOrderText(const FMountInspectorContainer& Container)
{
	const int32 Order = Container.GetOrder();
	return Order != INDEX_NONE ? LexToString(Order) : FString(TEXT("None"));
}

void DumpSnapshot(const TArray<FString>& Args)
{
	FMountInspectorModel& Model = FMountInspectorModule::Get().GetModel();

	const double RefreshStartTime = FPlatformTime::Seconds();
	Model.Refresh(/*bScanDisk*/ true);
	const double RefreshMilliseconds = (FPlatformTime::Seconds() - RefreshStartTime) * 1000.0;

	const FMountInspectorSnapshot& Snapshot = Model.GetSnapshot();
	const FString Filter = Args.Num() > 0 ? Args[0] : FString();

	UE_LOGF(LogMountInspector, Display, "MountInspector snapshot: %d containers, %d providers, %d scanned folders, refresh with disk scan took %.2f ms",
		Snapshot.Containers.Num(), Snapshot.Providers.Num(), Snapshot.ScannedFolders.Num(), RefreshMilliseconds);

	for (const FMountInspectorProviderInfo& Provider : Snapshot.Providers)
	{
		UE_LOGF(LogMountInspector, Display, "Provider %ls: %d files", *Provider.ProviderName.ToString(), Provider.NumFiles);
		for (const TPair<FString, FString>& Property : Provider.Properties)
		{
			UE_LOGF(LogMountInspector, Display, "    %ls=%ls", *Property.Key, *Property.Value);
		}
	}

	int32 NumListed = 0;
	for (const FMountInspectorContainer& Container : Snapshot.Containers)
	{
		if (!Filter.IsEmpty() && !Container.Name.Contains(Filter))
		{
			continue;
		}

		++NumListed;
		UE_LOGF(LogMountInspector, Display, "%-64ls pak=%-20ls utoc=%-20ls uondemandtoc=%-20ls editorOptional=%-20ls order=%-6ls dir=%ls",
			*Container.Name,
			*GetFileStateText(Container, EMountInspectorFileType::Pak),
			*GetFileStateText(Container, EMountInspectorFileType::Utoc),
			*GetFileStateText(Container, EMountInspectorFileType::OnDemandToc),
			*GetFileStateText(Container, EMountInspectorFileType::EditorOptionalUtoc),
			*GetOrderText(Container),
			*Container.Directory);
	}

	UE_LOGF(LogMountInspector, Display, "MountInspector listed %d of %d containers", NumListed, Snapshot.Containers.Num());
}

static IConsoleObject* GDumpCommand = nullptr;

void RegisterConsoleCommands()
{
	GDumpCommand = IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("MountInspector.Dump"),
		TEXT("Logs the state of every pak, utoc and uondemandtoc container. Optional argument: only list containers whose name contains it."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&DumpSnapshot));
}

void UnregisterConsoleCommands()
{
	if (GDumpCommand != nullptr)
	{
		IConsoleManager::Get().UnregisterConsoleObject(GDumpCommand);
		GDumpCommand = nullptr;
	}
}

} // namespace UE::MountInspector::Private

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
