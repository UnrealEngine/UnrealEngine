// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Interface/Asset/UnrealAssetProvenance.h"

#include "IAssetProvenanceModule.h"
#include "LogAssetProvenance.h"
#include "Misc/Attribute.h"
#include "Provenance/Data/ProvenanceStandardRef.h"
#include "Provenance/Interface/Asset/Token.h"
#include "Provenance/Interface/Asset/UnrealAssetEditScope.h"
#include "Provenance/Interface/IProvenanceStandard.h"
#include "Provenance/Interface/Read/IProvenanceReader.h"
#include "Provenance/Interface/Read/IUnrealManifestReader.h"
#include "Provenance/Interface/Write/IManifestBuilder.h"
#include "Provenance/Signing/SigningSetupWorkflow.h"
#include "Provenance/Utils/DataProvenanceSigningUtilsPrivate.h"
#include "Provenance/Utils/ErrorCodeUtils.h"
#include "Sensitivity/Data/SensitiveDataStorageArgs.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"

namespace UE::AssetProvenance::UAssetProvenanceDetail
{
/**
 * Signs InProvenance so that what is captured from it afterwards describes a version that will not move.
 *
 * @param InAssetPath Names the asset in whatever it has to say. Passed in because a stale asset cannot name itself.
 * @return Why it could not be signed, or nothing if it now is.
 */
static TValueOrError<void, FSignUnrealAssetError> SignForCapture(IUnrealAssetProvenance& InProvenance, const FString& InAssetPath)
{
	// Opened and closed here so the edit is over before the caller captures. Nothing is recorded beyond the signature,
	// so there is nothing for closing to save.
	const FUnrealAssetEditScopePtr Edit = InProvenance.TryBeginEdit(EProvenanceEditScopeFlags::None);
	if (!Edit)
	{
		UE_LOGF(LogAssetProvenance, Warning,
			"'%ls' holds changes that have to be signed before it can be used as an ingredient, and it is gone, so it can no longer be signed.",
			*InAssetPath
			);
		return MakeError(ESignUnrealAssetErrorCode::Stale);
	}

	const TValueOrError<FSignAndEmbedReport, FSignUnrealAssetError> Signed = Edit->SignAsset();
	if (Signed.HasError())
	{
		UE_LOGF(LogAssetProvenance, Warning, "'%ls' holds changes that have to be signed before it can be used as an ingredient, and signing it failed. See the log above for the reason.",
			*InAssetPath);
		return MakeError(Signed.GetError());
	}

	// Worth saying plainly: the caller asked to reference this asset, not to change it, and its package has just been
	// rewritten.
	UE_LOGF(LogAssetProvenance, Log, "Signed '%ls' so that it can be referenced as an ingredient.", *InAssetPath);
	return MakeValue();
}

/** Names the asset in the log and broadcasts InOnUnstorable when InErrorCode says its sensitive data has nowhere to be stored. */
template<typename FenceErrorCodeType>
static void ReportIfNotStorable(FenceErrorCodeType InErrorCode, const FString& InAssetPath, const FOnUnstorableSensitiveData& InOnUnstorable)
{
	const TOptional<EUnstorableSensitiveDataOutcome> Outcome = ErrorCodeUtils::ToUnstorableSensitiveDataOutcome(InErrorCode);
	if (!Outcome)
	{
		return;
	}

	UE_LOGF(LogAssetProvenance, Warning, "'%ls' was not signed. See the log above.", *InAssetPath);
	InOnUnstorable.Broadcast(FUnstorableSensitiveData{ .Asset = FSoftObjectPath(InAssetPath), .Outcome = *Outcome });
}

/** Names the asset in the log and broadcasts InOnUnstorable. Call after signing succeeded and left the sensitive data out. */
static void ReportDropped(const FString& InAssetPath, const FOnUnstorableSensitiveData& InOnUnstorable)
{
	UE_LOGF(LogAssetProvenance, Warning, "'%ls' was signed without its sensitive provenance data. See the log above.", *InAssetPath);
	InOnUnstorable.Broadcast(FUnstorableSensitiveData{
		.Asset = FSoftObjectPath(InAssetPath),
		.Outcome = EUnstorableSensitiveDataOutcome::Dropped
	});
}

/**
 * Signs an export through the fence, and reports unstorable or dropped sensitive data for InAssetPath.
 *
 * @param InToErrorCode Maps why the fence failed.
 * @param InSign Calls the fence, returning what it did with the sensitive data.
 */
template<typename ErrorType, typename FenceErrorType>
static TValueOrError<void, ErrorType> SignExport(
	const FString& InAssetPath,
	const FOnUnstorableSensitiveData& InOnUnstorable,
	decltype(ErrorType::ErrorCode) (*InToErrorCode)(decltype(FenceErrorType::ErrorCode)),
	TFunctionRef<TValueOrError<ESensitiveDataSignOutcome, FenceErrorType>()> InSign
	)
{
	const TValueOrError<ESensitiveDataSignOutcome, FenceErrorType> Signed = InSign();
	if (Signed.HasError())
	{
		ReportIfNotStorable(Signed.GetError().ErrorCode, InAssetPath, InOnUnstorable);
		return MakeError<ErrorType>(InToErrorCode(Signed.GetError().ErrorCode));
	}

	if (Signed.GetValue() == ESensitiveDataSignOutcome::Dropped)
	{
		ReportDropped(InAssetPath, InOnUnstorable);
	}
	return MakeValue();
}
}

namespace UE::AssetProvenance
{
FUnrealAssetProvenance::FUnrealAssetProvenance(
	UObject& InOwner,
	FName InStandardIdentifier,
	TUniquePtr<IDataProvenance> InProvenance,
	TSharedRef<FSigningSetupWorkflow> InSigningSetupWorkflow
	)
	: Provenance(MoveTemp(InProvenance))
	, Owner(&InOwner)
	, OwnerPath(InOwner.GetPathName())
	, StandardIdentifier(InStandardIdentifier)
	, SigningSetupWorkflow(MoveTemp(InSigningSetupWorkflow))
	, LivenessToken(MakeShared<UAssetProvenanceDetail::FToken>())
{
	check(Provenance);
}

FUnrealAssetProvenance::~FUnrealAssetProvenance()
{
	ensureMsgf(!ActiveEditScopeData.IsSet(), TEXT("Pending edit is stale. Edits are not designed to outlive the owning provenance data. Clean it up."));
}

const IProvenanceReader& FUnrealAssetProvenance::GetReader() const
{
	return Provenance->Read();
}

const IUnrealManifestReader* FUnrealAssetProvenance::ReadWorkingManifest() const
{
	return Provenance->ReadWorkingManifest();
}

bool FUnrealAssetProvenance::HasUnsignedChanges() const
{
	return Provenance->HasUnsignedChanges();
}

TValueOrError<TSharedRef<ICapturedIngredient>, FCaptureAsIngredientUnrealAssetError> FUnrealAssetProvenance::CaptureAsIngredient(
	ECaptureAsIngredientFlags InFlags
	)
{
	if (HasActiveEditScope())
	{
		return MakeError<FCaptureAsIngredientUnrealAssetError>(ECaptureAsIngredientUnrealAssetErrorCode::EditInProgress);
	}

	// Nothing to do when signing is not allowed: the capture below refuses an asset holding unsigned changes on its own,
	// with the same NeedsManifest it has always answered, so there is no second way to say the same thing.
	const bool bMaySign = EnumHasAnyFlags(InFlags, ECaptureAsIngredientFlags::SignUnsignedChanges);
	if (bMaySign && HasUnsignedChanges())
	{
		const TValueOrError<void, FSignUnrealAssetError> Signed = UAssetProvenanceDetail::SignForCapture(*this, OwnerPath);
		if (Signed.HasError())
		{
			return MakeError<FCaptureAsIngredientUnrealAssetError>(
				ErrorCodeUtils::ToCaptureAsIngredientUnrealAssetErrorCode(Signed.GetError().ErrorCode)
				);
		}
	}

	const TValueOrError<TSharedRef<ICapturedIngredient>, FCaptureAsIngredientError> Captured = Provenance->CaptureAsIngredient();
	if (Captured.HasError())
	{
		return MakeError<FCaptureAsIngredientUnrealAssetError>(
			ErrorCodeUtils::ToCaptureAsIngredientUnrealAssetErrorCode(Captured.GetError().ErrorCode)
			);
	}
	return MakeValue(Captured.GetValue());
}

TUniquePtr<IDataProvenance> FUnrealAssetProvenance::CopyProvenanceData() const
{
	if (HasActiveEditScope())
	{
		return nullptr;
	}

	const TOptional<FProvenanceStandardRef> Standard = IAssetProvenanceModule::Get().GetStandardByName(StandardIdentifier);
	if (!Standard.IsSet())
	{
		UE_LOGF(LogAssetProvenance, Warning, "The provenance of '%ls' was not copied: its standard %ls is no longer registered.",
			*OwnerPath, *StandardIdentifier.ToString()
			);
		return nullptr;
	}

	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes);
	Provenance->Save(Writer);

	FMemoryReader Reader(Bytes);
	TUniquePtr<IDataProvenance> Copy = Standard->Standard->LoadProvenanceData(Reader);
	if (!Copy)
	{
		UE_LOGF(LogAssetProvenance, Warning, "The provenance of '%ls' was not copied: the %ls standard could not load the copy.",
			*OwnerPath, *StandardIdentifier.ToString()
			);
	}

	return Copy;
}

TValueOrError<void, FSignAndEmbedUnrealAssetError> FUnrealAssetProvenance::SignAndEmbedTo(
	IFileHandle& InSourceFile,
	IFileHandle& InDestinationFile,
	FStringView InFormat)
{
	// Reads the provenance data rather than editing it, so this needs no edit scope and leaves nothing to write back.
	const FSignAndEmbedToOptions Options{ .Flags = ESignManifestFlags::AddConvertedAction };
	const Sensitivity::FSensitiveDataStorageArgs StorageArgs{ .Asset = FSoftObjectPath(OwnerPath) };
	const auto Sign = [this, &StorageArgs, &InSourceFile, &InDestinationFile, InFormat, &Options]()
		-> TValueOrError<ESensitiveDataSignOutcome, FSignAndEmbedToWithSettingsError>
	{
		const TValueOrError<FSignAndEmbedToWithSettingsResult, FSignAndEmbedToWithSettingsError> Signed = DataProvenanceSigningUtils::SignAndEmbedTo(
			*Provenance, StandardIdentifier, StorageArgs, InSourceFile, InDestinationFile, InFormat, Options
			);
		if (Signed.HasError())
		{
			return MakeError(Signed.GetError());
		}
		return MakeValue(Signed.GetValue().SensitiveData);
	};

	return UAssetProvenanceDetail::SignExport<FSignAndEmbedUnrealAssetError, FSignAndEmbedToWithSettingsError>(
		OwnerPath, OnSensitiveDataUnstorableDelegate, &ErrorCodeUtils::ToSignAndEmbedUnrealAssetErrorCode, Sign
		);
}

TValueOrError<void, FSignToSidecarUnrealAssetError> FUnrealAssetProvenance::SignToSidecar(
	IFileHandle& InContentFile, IFileHandle& OutSidecarFile, FStringView InFormat, const FUnrealAssetSignToSidecarOptions& InOptions
	)
{
	// An open edit may still hold queued moves, or be part way through recording a change, so the manifest is not settled.
	if (HasActiveEditScope())
	{
		return MakeError<FSignToSidecarUnrealAssetError>(ESignToSidecarUnrealAssetErrorCode::EditInProgress);
	}

	// No RollForward, for the same reason as SignAndEmbedTo.
	const bool bAddConvertedAction = EnumHasAnyFlags(InOptions.Flags, EUnrealAssetSignToSidecarFlags::AddConvertedAction);
	const FSignToSidecarOptions Options{ .Flags = bAddConvertedAction ? ESignManifestFlags::AddConvertedAction : ESignManifestFlags::None };
	const Sensitivity::FSensitiveDataStorageArgs StorageArgs{ .Asset = FSoftObjectPath(OwnerPath) };
	const auto Sign = [this, &StorageArgs, &InContentFile, &OutSidecarFile, InFormat, &Options]()
		-> TValueOrError<ESensitiveDataSignOutcome, FSignToSidecarWithSettingsError>
	{
		const TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError> Signed = DataProvenanceSigningUtils::SignToSidecar(
			*Provenance, StandardIdentifier, StorageArgs, InContentFile, OutSidecarFile, InFormat, Options
			);
		if (Signed.HasError())
		{
			return MakeError(Signed.GetError());
		}
		return MakeValue(Signed.GetValue().SensitiveData);
	};

	return UAssetProvenanceDetail::SignExport<FSignToSidecarUnrealAssetError, FSignToSidecarWithSettingsError>(
		OwnerPath, OnSensitiveDataUnstorableDelegate, &ErrorCodeUtils::ToSignToSidecarUnrealAssetErrorCode, Sign
		);
}

FUnrealAssetEditScopePtr FUnrealAssetProvenance::TryBeginEdit(EProvenanceEditScopeFlags InFlags)
{
	if (HasActiveEditScope() || IsStale() 
		// We can extend for concurrency support in future if needed. For now, it's easier & cheaper to force the game thread.
		|| !ensure(IsInGameThread()))
	{
		return nullptr;
	}

	using namespace UAssetProvenanceDetail;

	// Set before the scope exists rather than by the scope, so that there is no moment in which a second call could get
	// one too. Assumes construction below cannot fail - true today, since nothing past this point throws or returns null.
	ActiveEditScopeData.Emplace();

	const TWeakPtr<FToken> WeakToken = LivenessToken;

	TUniquePtr<FUnrealAssetEditScope> Scope = MakeUnique<FUnrealAssetEditScope>(
		TAttribute<IDataProvenance*>::CreateLambda([this, WeakToken]()
		{
			return WeakToken.Pin() ? Provenance.Get() : nullptr;
		}),
		TAttribute<UObject*>::CreateLambda([this, WeakToken]()
		{
			return WeakToken.Pin() ? Owner.Get() : nullptr;
		}),
		TAttribute<FString>::CreateLambda([this, WeakToken]()
		{
			return WeakToken.Pin() ? OwnerPath : FString();
		}),
		StandardIdentifier,
		SigningSetupWorkflow,
		InFlags
		);
	Scope->OnPreSign().AddLambda([this, WeakToken](IManifestBuilder& InBuilder)
	{
		if (WeakToken.Pin())
		{
			FlushPendingMoves(InBuilder);
		}
	});
	Scope->OnSensitiveDataUnstorable().AddLambda([this, WeakToken](const FUnstorableSensitiveData& InUnstorable)
	{
		if (WeakToken.Pin())
		{
			OnSensitiveDataUnstorableDelegate.Broadcast(InUnstorable);
		}
	});
	Scope->OnEditScopeClosed().AddLambda([this, WeakToken](IManifestBuilder& InBuilder)
	{
		if (WeakToken.Pin())
		{
			HandleEditScopeClosed(InBuilder);
		}
	});
	return Scope;
}

ISensitiveDataRetriever& FUnrealAssetProvenance::GetSensitiveDataRetriever(int32 InManifestIndex)
{
	check(IsInGameThread());
	const int32 NumManifests = Provenance->Read().NumManifests();
	checkf(InManifestIndex >= 0 && InManifestIndex < NumManifests, TEXT("Manifest index %d is out of range; '%s' has %d manifests."),
		InManifestIndex, *OwnerPath, NumManifests
		);

	if (NumManifests != RetrieversManifestCount)
	{
		Retrievers.Reset();
		RetrieversManifestCount = NumManifests;
	}

	if (const TUniquePtr<FSensitiveDataRetriever>* const Existing = Retrievers.Find(InManifestIndex))
	{
		return **Existing;
	}

	const TWeakPtr<UAssetProvenanceDetail::FToken> WeakToken = LivenessToken;
	FFindProvenanceReader FindReader = [this, WeakToken, NumManifests]() -> const IProvenanceReader*
	{
		if (!WeakToken.Pin() || IsStale())
		{
			return nullptr;
		}

		const IProvenanceReader& Reader = Provenance->Read();
		return Reader.NumManifests() == NumManifests ? &Reader : nullptr;
	};
	TUniquePtr<FSensitiveDataRetriever> Retriever = MakeUnique<FSensitiveDataRetriever>(MoveTemp(FindReader), InManifestIndex);
	const TUniquePtr<FSensitiveDataRetriever>& Added = Retrievers.Add(InManifestIndex, MoveTemp(Retriever));
	return *Added;
}

void FUnrealAssetProvenance::SetOwner(UObject& InOwner)
{
	Owner = &InOwner;
	OwnerPath = InOwner.GetPathName();
}

void FUnrealAssetProvenance::RequestUpdateAssetPath(const FUnrealAssetInfo& InAssetInfo)
{
	if (ActiveEditScopeData)
	{
		ActiveEditScopeData->PendingMoves.Add(InAssetInfo);
		return;
	}

	Provenance->EditWorkingManifest().UpdateUnrealAssetInfo(InAssetInfo);
}

void FUnrealAssetProvenance::FlushPendingMoves(IManifestBuilder& InBuilder)
{
	if (!ActiveEditScopeData)
	{
		return;
	}

	for (const FUnrealAssetInfo& Move : ActiveEditScopeData->PendingMoves)
	{
		InBuilder.UpdateUnrealAssetInfo(Move);
	}
	ActiveEditScopeData->PendingMoves.Reset();
}

void FUnrealAssetProvenance::HandleEditScopeClosed(IManifestBuilder& InBuilder)
{
	FlushPendingMoves(InBuilder);
	ActiveEditScopeData.Reset();
}
}
