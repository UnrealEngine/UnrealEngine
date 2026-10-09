// Copyright Epic Games, Inc. All Rights Reserved.

#include "PakDebugInfoProvider.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Features/IModularFeatures.h"
#include "HAL/CriticalSection.h"
#include "IPlatformFilePak.h"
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

static FCriticalSection GProvidersCritical;
static TArray<TUniquePtr<FPakDebugInfoProvider>> GProviders;

static int32 FindProviderIndex(const FPakPlatformFile& PakPlatformFile)
{
	return GProviders.IndexOfByPredicate([&PakPlatformFile](const TUniquePtr<FPakDebugInfoProvider>& Provider)
		{
			return &Provider->GetPakPlatformFile() == &PakPlatformFile;
		});
}

void RegisterDebugProvider(FPakPlatformFile& PakPlatformFile)
{
	UE::TScopeLock ScopedLock(GProvidersCritical);

	/** FPakPlatformFile::Initialize can be called more than once on the same instance, for example by FFeaturePackContentSource. */
	if (FindProviderIndex(PakPlatformFile) != INDEX_NONE)
	{
		return;
	}

	TUniquePtr<FPakDebugInfoProvider> Provider = MakeUnique<FPakDebugInfoProvider>(PakPlatformFile);
	IModularFeatures::Get().RegisterModularFeature(UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider::FeatureName, Provider.Get());
	GProviders.Add(MoveTemp(Provider));
}

void UnregisterDebugProvider(FPakPlatformFile& PakPlatformFile)
{
	UE::TScopeLock ScopedLock(GProvidersCritical);

	const int32 ProviderIndex = FindProviderIndex(PakPlatformFile);
	if (ProviderIndex != INDEX_NONE)
	{
		/** UnregisterModularFeature waits for any gather in progress, so the provider can be destroyed straight after. */
		IModularFeatures::Get().UnregisterModularFeature(UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider::FeatureName, GProviders[ProviderIndex].Get());
		GProviders.RemoveAt(ProviderIndex);
	}
}

} // namespace UE::PakFile

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
