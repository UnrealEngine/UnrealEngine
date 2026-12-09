// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MountInspectorSnapshotBuilder.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Map.h"
#include "HAL/PlatformTime.h"
#include "Misc/Char.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"

namespace UE::MountInspector::Private
{

/** Matches FPackagePath::GetOptionalSegmentExtensionModifier(), which lives in CoreUObject. */
constexpr FStringView EditorOptionalSuffix = TEXTVIEW(".o");

TOptional<EMountInspectorFileType> GetFileType(FStringView Path)
{
	const FStringView Extension = FPathViews::GetExtension(Path);
	if (Extension.Equals(TEXT("pak"), ESearchCase::IgnoreCase))
	{
		return EMountInspectorFileType::Pak;
	}

	if (Extension.Equals(TEXT("utoc"), ESearchCase::IgnoreCase))
	{
		return FPathViews::GetBaseFilename(Path).EndsWith(EditorOptionalSuffix, ESearchCase::IgnoreCase)
			? EMountInspectorFileType::EditorOptionalUtoc
			: EMountInspectorFileType::Utoc;
	}

	if (Extension.Equals(TEXT("uondemandtoc"), ESearchCase::IgnoreCase))
	{
		return EMountInspectorFileType::OnDemandToc;
	}

	return {};
}

bool IsCompanionFile(FStringView Path)
{
	const FStringView Extension = FPathViews::GetExtension(Path);
	return Extension.Equals(TEXT("ucas"), ESearchCase::IgnoreCase) || Extension.Equals(TEXT("sig"), ESearchCase::IgnoreCase);
}

/**
 * The IoStore writer names every .ucas partition after the first <Name>_s<Index>.ucas, while the .utoc stays <Name>.utoc.
 * Removes the _s<Index> from InOutContainerPath when Path is such a partition.
 */
void RemovePartitionSuffix(FStringView Path, FStringView& InOutContainerPath)
{
	if (!FPathViews::GetExtension(Path).Equals(TEXT("ucas"), ESearchCase::IgnoreCase))
	{
		return;
	}

	int32 NumDigits = 0;
	while (NumDigits < InOutContainerPath.Len() && FChar::IsDigit(InOutContainerPath[InOutContainerPath.Len() - 1 - NumDigits]))
	{
		++NumDigits;
	}

	constexpr FStringView PartitionPrefix = TEXTVIEW("_s");
	const FStringView WithoutDigits = InOutContainerPath.LeftChop(NumDigits);
	if (NumDigits > 0 && WithoutDigits.EndsWith(PartitionPrefix, ESearchCase::IgnoreCase))
	{
		InOutContainerPath = WithoutDigits.LeftChop(PartitionPrefix.Len());
	}
}

EMountInspectorEntryState GetEntryState(const UE::IoDispatcherDebug::FMountFileRecord& Record, bool bOnDisk)
{
	using namespace UE::IoDispatcherDebug;

	switch (Record.State)
	{
	case EMountState::Mounted:
		return EMountInspectorEntryState::Mounted;

	case EMountState::Pending:
		return Record.Reason == EMountStateReason::HostGroup
			? EMountInspectorEntryState::PendingHostGroup
			: EMountInspectorEntryState::PendingEncryptionKey;

	case EMountState::Failed:
		return EMountInspectorEntryState::MountFailed;

	case EMountState::Unmounted:
	default:
		return bOnDisk ? EMountInspectorEntryState::Unmounted : EMountInspectorEntryState::Missing;
	}
}

/** When several records describe the same file, the most significant state wins, independent of provider order. */
int32 GetStatePrecedence(EMountInspectorEntryState State)
{
	switch (State)
	{
	case EMountInspectorEntryState::Mounted:
		return 3;

	case EMountInspectorEntryState::MountFailed:
		return 2;

	case EMountInspectorEntryState::PendingEncryptionKey:
	case EMountInspectorEntryState::PendingHostGroup:
		return 1;

	case EMountInspectorEntryState::Unmounted:
	case EMountInspectorEntryState::Missing:
	default:
		return 0;
	}
}

class FContainerMap
{
public:
	explicit FContainerMap(TArray<FMountInspectorContainer>& InContainers)
		: Containers(InContainers)
	{
	}

	/** FullPath must be full and normalized. */
	FMountInspectorFileEntry& FindOrAddFile(const FString& FullPath, EMountInspectorFileType FileType)
	{
		const FStringView ContainerPath = GetContainerPath(FullPath, FileType);
		int32& ContainerIndex = IndexByKey.FindOrAdd(MakeKey(ContainerPath), INDEX_NONE);
		if (ContainerIndex == INDEX_NONE)
		{
			ContainerIndex = Containers.Num();
			FMountInspectorContainer& NewContainer = Containers.AddDefaulted_GetRef();
			NewContainer.Name = FString(FPathViews::GetCleanFilename(ContainerPath));
			NewContainer.Directory = FString(FPathViews::GetPath(ContainerPath));
		}

		TOptional<FMountInspectorFileEntry>& File = Containers[ContainerIndex].Files[static_cast<uint8>(FileType)];
		if (!File.IsSet())
		{
			File.Emplace();
			File->Path = FullPath;
		}
		return *File;
	}

	/** FullPath must be full and normalized. Returns null if the file was not added. */
	const FMountInspectorFileEntry* FindFile(const FString& FullPath, EMountInspectorFileType FileType) const
	{
		const int32* ContainerIndex = IndexByKey.Find(MakeKey(GetContainerPath(FullPath, FileType)));
		if (ContainerIndex == nullptr)
		{
			return nullptr;
		}

		const TOptional<FMountInspectorFileEntry>& File = Containers[*ContainerIndex].Files[static_cast<uint8>(FileType)];
		return File.GetPtrOrNull();
	}

	/** ContainerPath is a full, normalized path without the extension. Returns null if no file of that container was added. */
	FMountInspectorContainer* FindContainer(FStringView ContainerPath)
	{
		const int32* ContainerIndex = IndexByKey.Find(MakeKey(ContainerPath));
		return ContainerIndex != nullptr ? &Containers[*ContainerIndex] : nullptr;
	}

private:
	static FStringView GetContainerPath(const FString& FullPath, EMountInspectorFileType FileType)
	{
		FStringView ContainerPath = FPathViews::GetBaseFilenameWithPath(FullPath);
		if (FileType == EMountInspectorFileType::EditorOptionalUtoc)
		{
			ContainerPath.LeftChopInline(EditorOptionalSuffix.Len());
		}
		return ContainerPath;
	}

	static FString MakeKey(FStringView ContainerPath)
	{
		return FString(ContainerPath).ToLower();
	}

	TArray<FMountInspectorContainer>& Containers;
	TMap<FString, int32> IndexByKey;
};

} // namespace UE::MountInspector::Private

void FMountInspectorSnapshotBuilder::Build(
	TConstArrayView<FMountDebugInfoGatherer::FProviderReport> Reports,
	TConstArrayView<FString> DiskFiles,
	TConstArrayView<FString> ReportedFilesOnDisk,
	TConstArrayView<FString> ScannedFolders,
	FMountInspectorSnapshot& OutSnapshot)
{
	using namespace UE::MountInspector::Private;

	OutSnapshot = FMountInspectorSnapshot();
	FContainerMap ContainerMap(OutSnapshot.Containers);

	for (TConstArrayView<FString> Files : { DiskFiles, ReportedFilesOnDisk })
	{
		for (const FString& DiskFile : Files)
		{
			if (TOptional<EMountInspectorFileType> FileType = GetFileType(DiskFile))
			{
				FMountInspectorFileEntry& File = ContainerMap.FindOrAddFile(DiskFile, *FileType);
				File.bOnDisk = true;
				File.State = EMountInspectorEntryState::Unmounted;
			}
		}
	}

	for (const FMountDebugInfoGatherer::FProviderReport& ProviderReport : Reports)
	{
		FMountInspectorProviderInfo& ProviderInfo = OutSnapshot.Providers.AddDefaulted_GetRef();
		ProviderInfo.ProviderName = ProviderReport.ProviderName;
		ProviderInfo.Properties = ProviderReport.MountInfo.Properties;
		ProviderInfo.NumFiles = ProviderReport.MountInfo.Files.Num();

		for (const UE::IoDispatcherDebug::FMountFileRecord& Record : ProviderReport.MountInfo.Files)
		{
			TOptional<EMountInspectorFileType> FileType = GetFileType(Record.Path);
			if (!FileType.IsSet())
			{
				continue;
			}

			FString FullPath = FPaths::ConvertRelativePathToFull(Record.Path);
			FPaths::NormalizeFilename(FullPath);

			/** The PakFile provider reports the containers next to a pak waiting for a key without checking that they exist. */
			if (Record.State == UE::IoDispatcherDebug::EMountState::Pending && Record.Reason == UE::IoDispatcherDebug::EMountStateReason::EncryptionKey)
			{
				const FMountInspectorFileEntry* ExistingFile = ContainerMap.FindFile(FullPath, *FileType);
				if (ExistingFile == nullptr || !ExistingFile->bOnDisk)
				{
					continue;
				}
			}

			FMountInspectorFileEntry& File = ContainerMap.FindOrAddFile(FullPath, *FileType);

			const EMountInspectorEntryState RecordState = GetEntryState(Record, File.bOnDisk);
			if (GetStatePrecedence(RecordState) >= GetStatePrecedence(File.State))
			{
				File.State = RecordState;
			}

			if (Record.Order != INDEX_NONE)
			{
				File.Order = Record.Order;
			}

			if (!Record.MountId.IsEmpty())
			{
				File.MountId = Record.MountId;
			}

			File.Details.Append(Record.Details);
		}
	}

	// After the provider records, so a container that only a provider reported still gets its companions.
	for (const FString& DiskFile : DiskFiles)
	{
		if (!IsCompanionFile(DiskFile))
		{
			continue;
		}

		FStringView ContainerPath = FPathViews::GetBaseFilenameWithPath(DiskFile);
		RemovePartitionSuffix(DiskFile, ContainerPath);

		// <Name>.o.ucas belongs to <Name>.o.utoc, which is grouped under <Name>.
		const bool bEditorOptional = ContainerPath.EndsWith(EditorOptionalSuffix, ESearchCase::IgnoreCase);
		if (bEditorOptional)
		{
			ContainerPath.LeftChopInline(EditorOptionalSuffix.Len());
		}

		if (FMountInspectorContainer* Container = ContainerMap.FindContainer(ContainerPath))
		{
			FMountInspectorCompanionFile& CompanionFile = Container->CompanionFiles.AddDefaulted_GetRef();
			CompanionFile.Path = DiskFile;
			CompanionFile.bEditorOptional = bEditorOptional;
		}
	}

	OutSnapshot.Containers.Sort([](const FMountInspectorContainer& A, const FMountInspectorContainer& B)
		{
			const int32 NameCompare = A.Name.Compare(B.Name, ESearchCase::IgnoreCase);
			if (NameCompare != 0)
			{
				return NameCompare < 0;
			}
			return A.Directory.Compare(B.Directory, ESearchCase::IgnoreCase) < 0;
		});

	OutSnapshot.ScannedFolders = ScannedFolders;
	OutSnapshot.TimeStamp = FPlatformTime::Seconds();
}

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
