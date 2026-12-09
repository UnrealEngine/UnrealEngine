// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ViewModel/MountInspectorViewModelTypes.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Misc/Paths.h"
#include "MountInspectorTypes.h"

namespace UE::MountInspector::Private
{

static bool IsProblemState(EMountInspectorEntryState State)
{
	return State == EMountInspectorEntryState::PendingEncryptionKey
		|| State == EMountInspectorEntryState::PendingHostGroup
		|| State == EMountInspectorEntryState::MountFailed;
}

static bool HasFileInState(const FMountInspectorContainer& Container, bool (*StatePredicate)(EMountInspectorEntryState))
{
	for (const TOptional<FMountInspectorFileEntry>& File : Container.Files)
	{
		if (File.IsSet() && StatePredicate(File->State))
		{
			return true;
		}
	}

	return false;
}

bool HasProblem(const FMountInspectorContainer& Container)
{
	return HasFileInState(Container, &IsProblemState);
}

bool IsStateFilterAvailable(const FMountInspectorSnapshot& Snapshot, EMountInspectorStateFilter StateFilter)
{
	switch (StateFilter)
	{
	case EMountInspectorStateFilter::NoBundle:
	case EMountInspectorStateFilter::BundleWarnings:
		return Snapshot.AreBundlesInUse();
	default:
		return true;
	}
}

bool PassesStateFilter(const FMountInspectorSnapshot& Snapshot, const FMountInspectorContainer& Container, EMountInspectorStateFilter StateFilter)
{
	switch (StateFilter)
	{
	case EMountInspectorStateFilter::Mounted:
		return Container.IsAnyFileMounted();
	case EMountInspectorStateFilter::Unmounted:
		return HasFileInState(Container,
			[](EMountInspectorEntryState State)
			{
				return State == EMountInspectorEntryState::Unmounted;
			});
	case EMountInspectorStateFilter::Missing:
		return HasFileInState(Container,
			[](EMountInspectorEntryState State)
			{
				return State == EMountInspectorEntryState::Missing;
			});
	case EMountInspectorStateFilter::Problems:
		return HasProblem(Container);
	case EMountInspectorStateFilter::NoBundle:
		// Every file looks unbundled until ownership is known.
		return Snapshot.BundleOwnership == EMountInspectorBundleOwnership::Known && GetUnbundledFileTypeMask(Container) != 0;
	case EMountInspectorStateFilter::BundleWarnings:
		return Container.BundleWarnings != EMountInspectorBundleWarnings::None;
	default:
		return true;
	}
}

uint8 GetUnbundledFileTypeMask(const FMountInspectorContainer& Container)
{
	uint8 FileTypeMask = 0;
	for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
	{
		const TOptional<FMountInspectorFileEntry>& File = Container.Files[FileTypeIndex];
		if (File.IsSet() && File->OwningBundle.IsNone())
		{
			FileTypeMask |= static_cast<uint8>(1 << FileTypeIndex);
		}
	}

	return FileTypeMask;
}

FString MakeDisplayDirectory(const FString& Directory, bool bFullPaths)
{
	if (bFullPaths)
	{
		return Directory;
	}

	static const FString RootDirectory = []()
	{
		FString RootDirectoryPath = FPaths::ConvertRelativePathToFull(FPaths::RootDir());
		FPaths::NormalizeDirectoryName(RootDirectoryPath);
		return RootDirectoryPath + TEXT("/");
	}();

	if (Directory.StartsWith(RootDirectory, ESearchCase::IgnoreCase))
	{
		return Directory.RightChop(RootDirectory.Len());
	}

	return Directory;
}

bool IsSplitPairCause(const FMountInspectorContainer& Container, FName OwningBundle, bool bNeededForMount)
{
	if (!bNeededForMount || !EnumHasAnyFlags(Container.BundleWarnings, EMountInspectorBundleWarnings::SplitPair))
	{
		return false;
	}

	// Files are visited in the order the bundle gatherer computes the warning in, so the file it compares the others with is never a cause.
	for (uint8 FileTypeIndex = 0; FileTypeIndex < static_cast<uint8>(EMountInspectorFileType::Num); ++FileTypeIndex)
	{
		const EMountInspectorFileType FileType = static_cast<EMountInspectorFileType>(FileTypeIndex);
		const TOptional<FMountInspectorFileEntry>& File = Container.GetFile(FileType);
		if (File.IsSet() && (FileType == EMountInspectorFileType::Pak || FileType == EMountInspectorFileType::Utoc))
		{
			return File->OwningBundle != OwningBundle;
		}
	}

	for (const FMountInspectorCompanionFile& CompanionFile : Container.CompanionFiles)
	{
		if (!CompanionFile.bEditorOptional)
		{
			return CompanionFile.OwningBundle != OwningBundle;
		}
	}

	return false;
}

} // namespace UE::MountInspector::Private

const TCHAR* LexToString(EMountInspectorStateFilter Filter)
{
	switch (Filter)
	{
	case EMountInspectorStateFilter::All:
		return TEXT("All");
	case EMountInspectorStateFilter::Mounted:
		return TEXT("Mounted");
	case EMountInspectorStateFilter::Unmounted:
		return TEXT("Unmounted");
	case EMountInspectorStateFilter::Missing:
		return TEXT("Missing");
	case EMountInspectorStateFilter::Problems:
		return TEXT("Problems");
	case EMountInspectorStateFilter::NoBundle:
		return TEXT("No bundle");
	case EMountInspectorStateFilter::BundleWarnings:
		return TEXT("Bundle warnings");
	default:
		return TEXT("Unknown");
	}
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
