// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestPackageStore.h"

#include "Async/Future.h"
#include "Memory/CompositeBuffer.h"
#include "Misc/ScopeLock.h"
#include "Serialization/BasePackageWriter.h"
#include "Serialization/PackageWriterToSharedBuffer.h"

namespace UE::Cook::Tests
{

class FTestPackageWriter final : public TPackageWriterToSharedBuffer<FBaseCookedPackageWriter>
{
public:
	using FAttachmentCallback = TUniqueFunction<void(FName PackageName, FUtf8StringView AttachmentKey, FCbObject&& Attachment)>;

	explicit FTestPackageWriter(FTestPackageStore& InStore)
		: Store(InStore)
	{
	}

	void SetCooker(UE::PackageWriter::Private::ICookerInterface* InCooker) override
	{
		Cooker = InCooker;
	}

	bool InternalTryReadClassesOfExportsInUnloadedPackage(FName PackageName, TMap<FString, FString>& OutObjectPathToClassPath) const override
	{
		return Cooker->InternalTryReadClassesOfExportsInUnloadedPackage(PackageName, OutObjectPathToClassPath);
	}

	FCookCapabilities GetCookCapabilities() const override
	{
		FCookCapabilities Result = TPackageWriterToSharedBuffer::GetCookCapabilities();
		Result.bOplogAttachments = true;
		return Result;
	}

	void RegisterDeterminismHelper(UObject* SourceObject, const TRefCountPtr<IDeterminismHelper>& DeterminismHelper) override
	{
		Cooker->RegisterDeterminismHelper(this, SourceObject, DeterminismHelper);
	}

	void Initialize(const FCookInfo& Info) override
	{
		if (Info.bFullBuild)
		{
			RemoveCookedPackages();
		}
	}

	void BeginCook(const FCookInfo& Info) override
	{
	}

	void EndCook(const FCookInfo& Info) override
	{
	}

	void PopulateOplog(const FAssetRegistryState& PreviousState, int32& OutNumOplogPackages) override
	{
		FScopeLock ScopeLock(&Store.Lock);
		OutNumOplogPackages = Store.Packages.Num();
	}

	void UpdateLastReferenceDateAndPruneStaleOps(Artifact::FUpdateOplogPackagesContext& OplogContext) override
	{
	}

	TArray<FName> GetOplogPackageNames() override
	{
		FScopeLock ScopeLock(&Store.Lock);
		TArray<FName> Names;
		Store.Packages.GenerateKeyArray(Names);
		return Names;
	}

	FCbObject GetOplogAttachment(FName PackageName, FUtf8StringView AttachmentKey) override
	{
		FScopeLock ScopeLock(&Store.Lock);
		const FTestPackageStore::FPackage* Package = Store.Packages.Find(PackageName);
		const FCbObject* Attachment = Package ? Package->Attachments.Find(FName(AttachmentKey)) : nullptr;
		return Attachment ? *Attachment : FCbObject();
	}

	void GetOplogAttachments(TArrayView<FName> PackageNames, TArrayView<FUtf8StringView> AttachmentKeys, FAttachmentCallback&& Callback) override
	{
		for (FName PackageName : PackageNames)
		{
			for (FUtf8StringView AttachmentKey : AttachmentKeys)
			{
				Callback(PackageName, AttachmentKey, GetOplogAttachment(PackageName, AttachmentKey));
			}
		}
	}

	void GetBaseGameOplogAttachments(TArrayView<FName> PackageNames, TArrayView<FUtf8StringView> AttachmentKeys, FAttachmentCallback&& Callback) override
	{
		for (FName PackageName : PackageNames)
		{
			for (FUtf8StringView AttachmentKey : AttachmentKeys)
			{
				Callback(PackageName, AttachmentKey, FCbObject());
			}
		}
	}

	ECommitStatus GetCommitStatus(FName PackageName) override
	{
		FScopeLock ScopeLock(&Store.Lock);
		const FTestPackageStore::FPackage* Package = Store.Packages.Find(PackageName);
		return Package ? Package->Status : ECommitStatus::NotCommitted;
	}

	void RemoveCookedPackages(TArrayView<const FName> PackageNamesToRemove) override
	{
		FScopeLock ScopeLock(&Store.Lock);
		for (FName PackageName : PackageNamesToRemove)
		{
			Store.Packages.Remove(PackageName);
		}
	}

	void RemoveCookedPackages() override
	{
		FScopeLock ScopeLock(&Store.Lock);
		Store.Packages.Empty();
		Store.Ops.Empty();
	}

	void AppendOp(FName KeyName, FCbObject Payload) override
	{
		FScopeLock ScopeLock(&Store.Lock);
		Store.Ops.Add(KeyName, MoveTemp(Payload));
	}

	EIoErrorCode TryGetOplogEntry(FUtf8StringView KeyName, FCbObject& OutEntry) override
	{
		FScopeLock ScopeLock(&Store.Lock);
		const FCbObject* Payload = Store.Ops.Find(FName(KeyName));
		OutEntry = Payload ? *Payload : FCbObject();
		return Payload ? EIoErrorCode::Ok : EIoErrorCode::NotFound;
	}

	TFuture<FCbObject> WriteMPCookMessageForPackage(FName PackageName) override
	{
		return MakeFulfilledPromise<FCbObject>().GetFuture();
	}

	bool TryReadMPCookMessageForPackage(FName PackageName, FCbObjectView Message) override
	{
		return true;
	}

	EPackageWriterResult BeginCacheForCookedPlatformData(FBeginCacheForCookedPlatformDataInfo& Info) override
	{
		return Cooker->CookerBeginCacheForCookedPlatformData(Info);
	}

	void CommitPackageInternal(FPackageWriterRecords::FPackage&& Record, const FCommitPackageInfo& Info) override
	{
		FScopeLock ScopeLock(&Store.Lock);
		FTestPackageStore::FPackage& Package = Store.Packages.FindOrAdd(Info.PackageName);
		Package.Status = Info.Status;
		Package.Attachments.Reset();
		for (const FCommitAttachmentInfo& Attachment : Info.Attachments)
		{
			Package.Attachments.Add(Attachment.Key, Attachment.Value);
		}
		// One output per package and no bulk data, which the tests do not need; a commit without a package keeps the data
		if (Info.Status == ECommitStatus::Success && !Record.Packages.IsEmpty())
		{
			TArray<FSharedBuffer> Parts;
			for (const FWritePackageRecord& Part : Record.Packages)
			{
				Parts.Add(Part.Buffer);
			}
			Package.Data = FCompositeBuffer(Parts).ToShared();
			Package.HeaderSize = Record.Packages[0].Info.HeaderSize;
			Store.Committed.Add(Info.PackageName);
		}
	}

	TMap<FName, TRefCountPtr<FPackageHashes>>& GetPackageHashes() override
	{
		return PackageHashes;
	}

private:
	FTestPackageStore& Store;
	UE::PackageWriter::Private::ICookerInterface* Cooker = nullptr;
	TMap<FName, TRefCountPtr<FPackageHashes>> PackageHashes;
};

ICookedPackageWriter* FTestPackageStore::CreateWriter()
{
	return new FTestPackageWriter(*this);
}

TArray<FName> FTestPackageStore::TakeCommitted()
{
	FScopeLock ScopeLock(&Lock);
	TArray<FName> Result = MoveTemp(Committed);
	Committed.Reset();
	Result.Sort(FNameLexicalLess());
	return Result;
}

}

#endif // WITH_LOW_LEVEL_TESTS
