// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "Engine/Experimental/StreamableManagerError.h"
#include "IO/PackageId.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinaryWriter.h"
#include "UObject/UObjectGlobals.h"

UE_DEFINE_ERROR_MODULE(StreamableManager);

UE_DEFINE_ERROR(StreamableManager, PackageLoadFailed);
UE_DEFINE_ERROR(StreamableManager, PackageLoadCanceled);
UE_DEFINE_ERROR(StreamableManager, DownloadError);
UE_DEFINE_ERROR(StreamableManager, PackageNameInvalid);
UE_DEFINE_ERROR(StreamableManager, IoStoreNotFound);
UE_DEFINE_ERROR(StreamableManager, SyncLoadIncomplete);
UE_DEFINE_ERROR(StreamableManager, AsyncLoadFailed);
UE_DEFINE_ERROR(StreamableManager, AsyncLoadCancelled);
UE_DEFINE_ERROR(StreamableManager, AsyncLoadUnknownError);
UE_DEFINE_ERROR(StreamableManager, UnknownError);
UE_DEFINE_ERROR(StreamableManager, AsyncLoadNotInstalled);
UE_DEFINE_ERROR(StreamableManager, AsyncLoadNotLoadable);

UE_DEFINE_ERROR_CONTEXT(StreamableManager, AdditionalContext)
UE_DEFINE_ERROR_CONTEXT(StreamableManager, RequestContext);
UE_DEFINE_ERROR_CONTEXT(StreamableManager, RequestedPackageChunkContext);

namespace StreamableManager
{

void SerializeForError(FCbWriter& Writer, const FRequestedAssetPaths& RequestedAssets)
{
	Writer.BeginArray();

	for (const FSoftObjectPath& Path : RequestedAssets.Paths)
	{
		TStringBuilder<512> Entry;
		Path.AppendString(Entry);

		const FName PackageName = Path.GetLongPackageFName();
		if (!PackageName.IsNone())
		{
			Entry << TEXTVIEW(" Package=") << PackageName;
			Entry.Appendf(TEXT(" PackageId=0x%016llX"), FPackageId::FromName(PackageName).Value());
		}

		Writer.AddString(Entry.ToView());
	}

	Writer.EndArray();
}

UE::UnifiedError::FError GetStreamableError(EAsyncLoadingResult::Type Result)
{
	switch (Result)
	{
	case EAsyncLoadingResult::Failed:
	case EAsyncLoadingResult::FailedMissing:
	case EAsyncLoadingResult::FailedLinker:
		// We could supply an error string if async loading bubbled one up...
		// Possibly GetExplanationForUnavailablePackage?
		return ::StreamableManager::AsyncLoadFailed();
	case EAsyncLoadingResult::FailedNotInstalled:
		return ::StreamableManager::AsyncLoadNotInstalled();
	case EAsyncLoadingResult::Canceled:
		return ::StreamableManager::AsyncLoadCancelled();
	case EAsyncLoadingResult::NotLoadable:
		return ::StreamableManager::AsyncLoadNotLoadable();
	}

	return ::StreamableManager::AsyncLoadUnknownError((int32)Result);
}

} // namespace StreamableManager