// Copyright Epic Games, Inc. All Rights Reserved.

#include "PakDebugInfoProvider.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Features/IModularFeatures.h"
#include "IPlatformFilePak.h"
#include "Misc/AssertionMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"

namespace UE::PakFile
{

class FPakDebugInfoProvider final : public UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider
{
public:
	explicit FPakDebugInfoProvider(FPakPlatformFile& InPakPlatformFile)
		: PakPlatformFile(InPakPlatformFile)
	{
	}

	const FPakPlatformFile& GetPakPlatformFile() const
	{
		return PakPlatformFile;
	}

	virtual FName GetProviderName() const override
	{
		return FName("PakFile");
	}

	virtual void GatherMountInfo(UE::IoDispatcherDebug::FMountInfoBuilder& Builder) const override
	{
		using namespace UE::IoDispatcherDebug;

		{
			UE::TScopeLock ScopedLock(PakPlatformFile.PakListCritical);

			for (const FPakPlatformFile::FPakListEntry& Entry : PakPlatformFile.PakFiles)
			{
				FMountFileRecord Record;
				Record.Path = Entry.PakFile->GetFilename();
				Record.Type = EMountFileType::Pak;
				Record.State = EMountState::Mounted;
				Record.Order = static_cast<int32>(Entry.ReadOrder);
				Record.Details.Emplace(TEXT("MountPoint"), Entry.PakFile->GetMountPoint());
				Record.Details.Emplace(TEXT("PakchunkIndex"), LexToString(Entry.PakFile->PakGetPakchunkIndex()));
				Builder.AddFile(MoveTemp(Record));
			}
		}

		/**
		 * Paks waiting for an encryption key are not reported. PendingEncryptedPakFiles is added to and removed from
		 * without any lock (FPakPlatformFile::Mount, RegisterEncryptionKey), so iterating it here could read freed memory.
		 */

		TArray<FString> PakFolders;
		FPakPlatformFile::GetPakFolders(FCommandLine::Get(), PakFolders);
		for (FString& PakFolder : PakFolders)
		{
			Builder.AddProperty(TEXT("PakFolder"), MoveTemp(PakFolder));
		}
	}

	virtual void GetActions(const FString& TargetId, TArray<UE::IoDispatcherDebug::FActionInfo>& OutActions) const override
	{
	}

	virtual void ExecuteAction(
		FName ActionName,
		const FString& TargetId,
		TConstArrayView<TPair<FString, FString>> Params,
		TUniqueFunction<void(UE::IoDispatcherDebug::FActionResult&&)>&& OnComplete) override
	{
		UE::IoDispatcherDebug::FActionResult Result;
		Result.Message = FString::Printf(TEXT("PakFile does not support action '%s'"), *ActionName.ToString());
		OnComplete(MoveTemp(Result));
	}

private:
	FPakPlatformFile& PakPlatformFile;
};

static TUniquePtr<FPakDebugInfoProvider> GProvider;

void RegisterDebugProvider(FPakPlatformFile& PakPlatformFile)
{
	if (!ensureMsgf(!GProvider.IsValid(), TEXT("A second FPakPlatformFile was initialized. Only the first one is reported to IoDispatcher debug tools.")))
	{
		return;
	}

	GProvider = MakeUnique<FPakDebugInfoProvider>(PakPlatformFile);
	IModularFeatures::Get().RegisterModularFeature(UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider::FeatureName, GProvider.Get());
}

void UnregisterDebugProvider(FPakPlatformFile& PakPlatformFile)
{
	if (GProvider.IsValid() && &GProvider->GetPakPlatformFile() == &PakPlatformFile)
	{
		IModularFeatures::Get().UnregisterModularFeature(UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider::FeatureName, GProvider.Get());
		GProvider.Reset();
	}
}

} // namespace UE::PakFile

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
