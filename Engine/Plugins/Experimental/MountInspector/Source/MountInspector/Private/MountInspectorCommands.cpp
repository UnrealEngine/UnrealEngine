// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MountInspectorCommands.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CString.h"
#include "Misc/StringBuilder.h"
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

/** The distinct owning bundles of the container's files, comma separated. */
FString GetOwningBundlesText(const FMountInspectorContainer& Container)
{
	TArray<FName, TInlineAllocator<2>> OwningBundles;
	for (const TOptional<FMountInspectorFileEntry>& File : Container.Files)
	{
		if (File.IsSet() && !File->OwningBundle.IsNone())
		{
			OwningBundles.AddUnique(File->OwningBundle);
		}
	}

	if (OwningBundles.IsEmpty())
	{
		return FString(TEXT("None"));
	}

	TStringBuilder<256> Text;
	for (FName OwningBundle : OwningBundles)
	{
		if (Text.Len() > 0)
		{
			Text << TEXT(',');
		}
		Text << OwningBundle;
	}
	return FString(Text);
}

FString GetBundleWarningsText(const FMountInspectorContainer& Container)
{
	if (Container.BundleWarnings == EMountInspectorBundleWarnings::None)
	{
		return FString(TEXT("None"));
	}

	TStringBuilder<64> Text;
	AppendBundleWarnings(Container.BundleWarnings, Text);
	return FString(Text);
}

/** Logs which bundle's subset excluded each file of the container that a subset excluded. */
void LogSubsetExcludedFiles(const FMountInspectorContainer& Container)
{
	if (!EnumHasAnyFlags(Container.BundleWarnings, EMountInspectorBundleWarnings::SubsetExcluded))
	{
		return;
	}

	for (const TOptional<FMountInspectorFileEntry>& File : Container.Files)
	{
		if (File.IsSet() && !File->SubsetExcludedBundle.IsNone())
		{
			UE_LOGF(LogMountInspector, Display, "    %ls is excluded by the selected subset of %ls", *File->Path, *File->SubsetExcludedBundle.ToString());
		}
	}

	for (const FMountInspectorCompanionFile& CompanionFile : Container.CompanionFiles)
	{
		if (!CompanionFile.SubsetExcludedBundle.IsNone())
		{
			UE_LOGF(LogMountInspector, Display, "    %ls is excluded by the selected subset of %ls", *CompanionFile.Path, *CompanionFile.SubsetExcludedBundle.ToString());
		}
	}
}

/**
 * Appends Label and Value, then pads with spaces to Width and adds one separating space, so the next column starts at the same
 * place on every line. Padded here because UE_LOGF ignores the '-' flag when the width is passed with '*', so %-*ls right-aligns.
 */
void AppendColumn(FStringBuilderBase& Line, FStringView Label, FStringView Value, int32 Width)
{
	Line << Label << Value;
	for (int32 NumPaddingChars = Width - Value.Len(); NumPaddingChars > 0; --NumPaddingChars)
	{
		Line << TEXT(' ');
	}
	Line << TEXT(' ');
}

void DumpBundles(const FMountInspectorSnapshot& Snapshot)
{
	if (Snapshot.BundleOwnership == EMountInspectorBundleOwnership::NoBundleManager)
	{
		UE_LOGF(LogMountInspector, Display, "Install bundles: not in use, there is no install bundle manager");
		return;
	}

	if (Snapshot.BundleOwnership == EMountInspectorBundleOwnership::NoBundles)
	{
		UE_LOGF(LogMountInspector, Display, "Install bundles: not in use, the install bundle manager has no bundles");
		return;
	}

	// Columns are as wide as their longest value, so long bundle names don't push the rest of their line out of alignment.
	TArray<FString> BundleNames;
	TArray<FString> Progresses;
	BundleNames.Reserve(Snapshot.Bundles.Num());
	Progresses.Reserve(Snapshot.Bundles.Num());
	int32 NameWidth = 0;
	int32 StateWidth = 0;
	int32 ProgressWidth = 0;
	for (const FMountInspectorBundle& Bundle : Snapshot.Bundles)
	{
		const FString& Name = BundleNames.Add_GetRef(Bundle.Name.ToString());
		const FString& Progress = Progresses.Add_GetRef(Bundle.Progress.IsSet() ? FString::Printf(TEXT("%.0f%%"), *Bundle.Progress * 100.0f) : FString(TEXT("None")));
		NameWidth = FMath::Max(NameWidth, Name.Len());
		StateWidth = FMath::Max(StateWidth, FCString::Strlen(LexToString(Bundle.State)));
		ProgressWidth = FMath::Max(ProgressWidth, Progress.Len());
	}

	UE_LOGF(LogMountInspector, Display, "%d install bundles", Snapshot.Bundles.Num());
	TStringBuilder<512> Line;
	for (int32 BundleIndex = 0; BundleIndex < Snapshot.Bundles.Num(); ++BundleIndex)
	{
		const FMountInspectorBundle& Bundle = Snapshot.Bundles[BundleIndex];
		Line.Reset();
		AppendColumn(Line, TEXTVIEW("Bundle "), BundleNames[BundleIndex], NameWidth);
		AppendColumn(Line, TEXTVIEW("state="), LexToString(Bundle.State), StateWidth);
		AppendColumn(Line, TEXTVIEW("mounted="), Bundle.bMounted ? TEXTVIEW("true") : TEXTVIEW("false"), 5);
		AppendColumn(Line, TEXTVIEW("ondemand="), Bundle.bIoStoreOnDemand ? TEXTVIEW("true") : TEXTVIEW("false"), 5);
		AppendColumn(Line, TEXTVIEW("progress="), Progresses[BundleIndex], ProgressWidth);
		Line.Appendf(TEXT("files=%d"), Bundle.Files.Num());
		UE_LOGF(LogMountInspector, Display, "%ls", *Line);
	}
}

/** One container line of MountInspector.Dump, formatted before printing so the column widths can be measured. */
struct FContainerDumpLine
{
	const FMountInspectorContainer* Container = nullptr;
	FString FileStates[static_cast<uint8>(EMountInspectorFileType::Num)];
	FString Order;
	FString OwningBundles;
	FString BundleWarnings;
};

void DumpSnapshot(const TArray<FString>& Args)
{
	FMountInspectorModel& Model = FMountInspectorModule::Get().GetModel();

	const double RefreshStartTime = FPlatformTime::Seconds();
	Model.Refresh(/*bScanDisk*/ true);
	const double RefreshEndTime = FPlatformTime::Seconds();
	Model.WaitForBackgroundWork();
	const double RefreshMilliseconds = (RefreshEndTime - RefreshStartTime) * 1000.0;
	const double BundleMatchingMilliseconds = (FPlatformTime::Seconds() - RefreshEndTime) * 1000.0;

	const FMountInspectorSnapshot& Snapshot = Model.GetSnapshot();
	const FString Filter = Args.Num() > 0 ? Args[0] : FString();

	UE_LOGF(LogMountInspector, Display, "MountInspector snapshot: %d containers, %d providers, %d scanned folders, refresh with disk scan took %.2f ms, waiting for bundle matching took %.2f ms",
		Snapshot.Containers.Num(), Snapshot.Providers.Num(), Snapshot.ScannedFolders.Num(), RefreshMilliseconds, BundleMatchingMilliseconds);

	for (const FMountInspectorProviderInfo& Provider : Snapshot.Providers)
	{
		UE_LOGF(LogMountInspector, Display, "Provider %ls: %d files", *Provider.ProviderName.ToString(), Provider.NumFiles);
		for (const TPair<FString, FString>& Property : Provider.Properties)
		{
			UE_LOGF(LogMountInspector, Display, "    %ls=%ls", *Property.Key, *Property.Value);
		}
	}

	DumpBundles(Snapshot);

	const bool bBundlesInUse = Snapshot.AreBundlesInUse();

	TArray<FContainerDumpLine> Lines;
	int32 NameWidth = 0;
	int32 FileStateWidths[static_cast<uint8>(EMountInspectorFileType::Num)] = {};
	int32 OrderWidth = 0;
	int32 OwningBundlesWidth = 0;
	int32 BundleWarningsWidth = 0;
	int32 NumWithBundleWarnings = 0;
	for (const FMountInspectorContainer& Container : Snapshot.Containers)
	{
		// Counted before the filter, so it covers the same containers as the total it is logged with.
		if (Container.BundleWarnings != EMountInspectorBundleWarnings::None)
		{
			++NumWithBundleWarnings;
		}

		if (!Filter.IsEmpty() && !Container.Name.Contains(Filter))
		{
			continue;
		}

		FContainerDumpLine& Line = Lines.AddDefaulted_GetRef();
		Line.Container = &Container;
		for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
		{
			Line.FileStates[FileTypeIndex] = GetFileStateText(Container, static_cast<EMountInspectorFileType>(FileTypeIndex));
			FileStateWidths[FileTypeIndex] = FMath::Max(FileStateWidths[FileTypeIndex], Line.FileStates[FileTypeIndex].Len());
		}
		Line.Order = GetOrderText(Container);
		Line.OwningBundles = GetOwningBundlesText(Container);
		Line.BundleWarnings = GetBundleWarningsText(Container);

		NameWidth = FMath::Max(NameWidth, Container.Name.Len());
		OrderWidth = FMath::Max(OrderWidth, Line.Order.Len());
		OwningBundlesWidth = FMath::Max(OwningBundlesWidth, Line.OwningBundles.Len());
		BundleWarningsWidth = FMath::Max(BundleWarningsWidth, Line.BundleWarnings.Len());
	}

	TStringBuilder<1024> Text;
	for (const FContainerDumpLine& Line : Lines)
	{
		Text.Reset();
		AppendColumn(Text, TEXTVIEW(""), Line.Container->Name, NameWidth);
		for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
		{
			TStringBuilder<32> Label;
			Label << LexToString(static_cast<EMountInspectorFileType>(FileTypeIndex)) << TEXT('=');
			AppendColumn(Text, Label, Line.FileStates[FileTypeIndex], FileStateWidths[FileTypeIndex]);
		}
		AppendColumn(Text, TEXTVIEW("order="), Line.Order, OrderWidth);
		if (bBundlesInUse)
		{
			AppendColumn(Text, TEXTVIEW("bundles="), Line.OwningBundles, OwningBundlesWidth);
			AppendColumn(Text, TEXTVIEW("warnings="), Line.BundleWarnings, BundleWarningsWidth);
		}
		Text << TEXT("dir=") << Line.Container->Directory;
		UE_LOGF(LogMountInspector, Display, "%ls", *Text);
		LogSubsetExcludedFiles(*Line.Container);
	}

	if (bBundlesInUse)
	{
		UE_LOGF(LogMountInspector, Display, "MountInspector listed %d of %d containers. %d of all containers have bundle warnings", Lines.Num(), Snapshot.Containers.Num(), NumWithBundleWarnings);
	}
	else
	{
		UE_LOGF(LogMountInspector, Display, "MountInspector listed %d of %d containers", Lines.Num(), Snapshot.Containers.Num());
	}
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
