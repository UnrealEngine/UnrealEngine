// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PakDebugInfoProvider.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Features/IModularFeatures.h"
#include "HAL/CriticalSection.h"
#include "IPlatformFilePak.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/PackagePath.h"
#include "Misc/PathViews.h"
#include "Misc/ScopeLock.h"
#include "Templates/UniquePtr.h"

namespace UE::PakFile
{

class FPakDebugInfoProvider final : public UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider
{
public:
	explicit FPakDebugInfoProvider(FDefaultPakPlatformFile& InPakPlatformFile)
		: PakPlatformFile(InPakPlatformFile)
	{
	}

	const FDefaultPakPlatformFile& GetPakPlatformFile() const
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

		PakPlatformFile.ForEachMountedPak([&Builder](const FPakFileBase& PakFile, uint32 ReadOrder)
			{
				FMountFileRecord Record;
				Record.Path = PakFile.PakGetPakFilename();
				Record.Type = EMountFileType::Pak;
				Record.State = EMountState::Mounted;
				Record.Order = static_cast<int32>(ReadOrder);
				Record.Details.Emplace(TEXT("MountPoint"), PakFile.PakGetMountPoint());
				Record.Details.Emplace(TEXT("PakchunkIndex"), LexToString(PakFile.PakGetPakchunkIndex()));
				Builder.AddFile(MoveTemp(Record));
			});

		PakPlatformFile.ForEachPendingEncryptedPak([&Builder](const FDefaultPakPlatformFile::FPakListDeferredEntry& Entry, bool bMountsContainer)
			{
				/** The entry stores the requested order. Mount adds the patch offset when the key arrives. */
				const uint32 ReadOrder = Entry.ReadOrder + FDefaultPakPlatformFile::GetPatchPakOrderOffset(Entry.Filename);

				auto AddRecord = [&Builder, &Entry, ReadOrder](const FString& Path, EMountFileType Type)
					{
						FMountFileRecord Record;
						Record.Path = Path;
						Record.Type = Type;
						Record.State = Entry.bMountRetryFailed ? EMountState::Failed : EMountState::Pending;
						Record.Reason = Entry.bMountRetryFailed ? EMountStateReason::None : EMountStateReason::EncryptionKey;
						Record.Order = static_cast<int32>(ReadOrder);
						/** Empty when the mount point will come from the pak itself. */
						if (!Entry.Path.IsEmpty())
						{
							Record.Details.Emplace(TEXT("MountPoint"), Entry.Path);
						}

						Record.Details.Emplace(TEXT("PakchunkIndex"), LexToString(Entry.PakchunkIndex));
						Record.Details.Emplace(TEXT("EncryptionKeyGuid"), Entry.EncryptionKeyGuid.ToString());
						Builder.AddFile(MoveTemp(Record));
					};

				/** Patch containers are deferred by their .utoc. */
				if (FPathViews::GetExtension(Entry.Filename).Equals(TEXTVIEW("utoc"), ESearchCase::IgnoreCase))
				{
					AddRecord(Entry.Filename, EMountFileType::IoStoreToc);
					return;
				}

				AddRecord(Entry.Filename, EMountFileType::Pak);

				/** After a failed retry nothing waits for the key, so only the .pak is reported. */
				if (!bMountsContainer || Entry.bMountRetryFailed)
				{
					return;
				}

				/**
				 * Mount defers a pak before it tries the containers next to it, so they wait on the same key.
				 * They are reported without checking that they exist, to keep the gather free of file I/O. MountInspector drops the ones that are not on disk.
				 */
				AddRecord(FPathViews::ChangeExtension(Entry.Filename, TEXTVIEW("utoc")), EMountFileType::IoStoreToc);

#if WITH_EDITOR
				const FString OptionalSegmentExtension = FString::Printf(TEXT("%s.utoc"), FPackagePath::GetOptionalSegmentExtensionModifier());
				AddRecord(FPathViews::ChangeExtension(Entry.Filename, OptionalSegmentExtension), EMountFileType::IoStoreToc);
#endif // WITH_EDITOR
			});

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
	FDefaultPakPlatformFile& PakPlatformFile;
};

static FCriticalSection GProvidersCritical;
static TArray<TUniquePtr<FPakDebugInfoProvider>> GProviders;

static int32 FindProviderIndex(const FDefaultPakPlatformFile& PakPlatformFile)
{
	return GProviders.IndexOfByPredicate([&PakPlatformFile](const TUniquePtr<FPakDebugInfoProvider>& Provider)
		{
			return &Provider->GetPakPlatformFile() == &PakPlatformFile;
		});
}

void RegisterDebugProvider(FDefaultPakPlatformFile& PakPlatformFile)
{
	UE::TScopeLock ScopedLock(GProvidersCritical);

	/** FDefaultPakPlatformFile::Initialize can be called more than once on the same instance, for example by FFeaturePackContentSource. */
	if (FindProviderIndex(PakPlatformFile) != INDEX_NONE)
	{
		return;
	}

	TUniquePtr<FPakDebugInfoProvider> Provider = MakeUnique<FPakDebugInfoProvider>(PakPlatformFile);
	IModularFeatures::Get().RegisterModularFeature(UE::IoDispatcherDebug::IIoDispatcherDebugInfoProvider::FeatureName, Provider.Get());
	GProviders.Add(MoveTemp(Provider));
}

void UnregisterDebugProvider(FDefaultPakPlatformFile& PakPlatformFile)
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
