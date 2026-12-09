// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Utils/DataProvenanceSigningUtils.h"

#include "AssetProvenanceModule.h"
#include "CoreGlobals.h"
#include "Misc/Optional.h"
#include "Provenance/Data/ProvenanceStandardRef.h"
#include "Provenance/Interface/IDataProvenance.h"
#include "Provenance/Sensitive/SensitiveSigningSession.h"
#include "Provenance/Sensitive/SensitiveSigningSessionUtils.h"
#include "Provenance/Sensitive/StagedExportFile.h"
#include "Provenance/Signing/ISigningSetupWorkflow.h"
#include "Provenance/Utils/DataProvenanceSigningUtilsPrivate.h"
#include "Provenance/Utils/ErrorCodeUtils.h"
#include "Sensitivity/Data/SensitiveDataStorageArgs.h"

namespace UE::AssetProvenance::DataProvenanceSigningDetail
{
/** @return InOverrideStandard if set, otherwise the default standard. Unset if neither exists. */
static TOptional<FProvenanceStandardRef> ResolveStandard(const TOptional<FProvenanceStandardRef>& InOverrideStandard)
{
	return InOverrideStandard ? InOverrideStandard : FAssetProvenanceModule::GetChecked().GetDefaultStandard();
}

/** Sets up signing and begins the session the project settings ask for. */
template<typename ErrorCodeType>
static TValueOrError<TUniquePtr<FSensitiveSigningSession>, ErrorCodeType> BeginSession(
	const IDataProvenance& InProvenance,
	FName InStandardIdentifier,
	const Sensitivity::FSensitiveDataStorageArgs& InStorageArgs,
	ErrorCodeType (*InToErrorCode)(ESensitiveSigningError)
	)
{
	FAssetProvenanceModule& Module = FAssetProvenanceModule::GetChecked();

	// Before the session stores anything, so a missing signer costs no upload.
	if (InProvenance.HasSensitiveInfo() && !Module.GetSigningSetupWorkflow().PrepareSigning(InStandardIdentifier))
	{
		return MakeError(ErrorCodeType::SigningNotConfigured);
	}

	const FSensitiveDataSettings Settings = Module.GetSettingsSnapshot().SensitiveData;
	TValueOrError<TUniquePtr<FSensitiveSigningSession>, ESensitiveSigningError> Session =
		SensitiveSigningSessionUtils::BeginWithProjectSettings(InProvenance, InStorageArgs, Settings);
	if (Session.HasError())
	{
		return MakeError(InToErrorCode(Session.GetError()));
	}

	return MakeValue(Session.StealValue());
}

/**
 * Commits what InSession stored, then writes InStaged, if signing went there, to InDestination. Cancels InPendingRollForward if either fails.
 * @param InPendingRollForward Null if the signing call asked for no roll forward.
 * @return Why it failed, or unset.
 */
template<typename ErrorCodeType>
static TOptional<ErrorCodeType> CommitAndPublish(
	FSensitiveSigningSession& InSession, const FStagedExportFile* InStaged, IFileHandle& InDestination, IPendingRollForward* InPendingRollForward
	)
{
	if (!InSession.Commit())
	{
		if (InPendingRollForward)
		{
			InPendingRollForward->Cancel();
		}
		return ErrorCodeType::SensitiveDataStoreFailed;
	}

	if (InStaged && !InStaged->CopyTo(InDestination))
	{
		if (InPendingRollForward)
		{
			InPendingRollForward->Cancel();
		}
		return ErrorCodeType::IoError;
	}

	return {};
}

static ESensitiveDataSignOutcome GetOutcome(const FSensitiveSigningSession& InSession)
{
	if (InSession.HasStoredData())
	{
		return ESensitiveDataSignOutcome::Stored;
	}

	return InSession.HasDroppedData() ? ESensitiveDataSignOutcome::Dropped : ESensitiveDataSignOutcome::NoneFound;
}
}

namespace UE::AssetProvenance::DataProvenanceSigningUtils
{
UE::Tasks::TTask<FSignAndEmbedToJobResult> LaunchSignAndEmbedTo(FSignAndEmbedToJob InJob)
{
	check(IsInGameThread());
	check(InJob.Provenance && InJob.SourceFile && InJob.DestinationFile);

	// The worker cannot set up signing, so it happens here.
	const TOptional<FProvenanceStandardRef> Standard = DataProvenanceSigningDetail::ResolveStandard(InJob.OverrideStandard);
	ISigningSetupWorkflow& Workflow = FAssetProvenanceModule::GetChecked().GetSigningSetupWorkflow();
	if (!Standard || !Workflow.PrepareSigning(Standard->Identifier))
	{
		return UE::Tasks::MakeCompletedTask<FSignAndEmbedToJobResult>(
			MoveTemp(InJob), MakeError(ESignAndEmbedToWithSettingsErrorCode::SigningNotConfigured)
			);
	}

	return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job = MoveTemp(InJob), ResolvedStandard = *Standard]() mutable
	{
		TValueOrError<FSignAndEmbedToWithSettingsResult, FSignAndEmbedToWithSettingsError> Signed = SignAndEmbedTo(
			*Job.Provenance, *Job.SourceFile, *Job.DestinationFile, Job.Format, Job.Options, ResolvedStandard
			);
		return FSignAndEmbedToJobResult(MoveTemp(Job), MoveTemp(Signed));
	});
}

UE::Tasks::TTask<FSignToSidecarJobResult> LaunchSignToSidecar(FSignToSidecarJob InJob)
{
	check(IsInGameThread());
	check(InJob.Provenance && InJob.ContentFile && InJob.SidecarFile);

	// The worker cannot set up signing, so it happens here.
	const TOptional<FProvenanceStandardRef> Standard = DataProvenanceSigningDetail::ResolveStandard(InJob.OverrideStandard);
	ISigningSetupWorkflow& Workflow = FAssetProvenanceModule::GetChecked().GetSigningSetupWorkflow();
	if (!Standard || !Workflow.PrepareSigning(Standard->Identifier))
	{
		return UE::Tasks::MakeCompletedTask<FSignToSidecarJobResult>(
			MoveTemp(InJob), MakeError(ESignToSidecarWithSettingsErrorCode::SigningNotConfigured)
			);
	}

	return UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job = MoveTemp(InJob), ResolvedStandard = *Standard]() mutable
	{
		TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError> Signed = SignToSidecar(
			*Job.Provenance, *Job.ContentFile, *Job.SidecarFile, Job.Format, Job.Options, ResolvedStandard
			);
		return FSignToSidecarJobResult(MoveTemp(Job), MoveTemp(Signed));
	});
}

TValueOrError<FSignAndEmbedToWithSettingsResult, FSignAndEmbedToWithSettingsError> SignAndEmbedTo(
	IDataProvenance& InProvenance,
	IFileHandle& InSourceFile,
	IFileHandle& InDestinationFile,
	FStringView InFormat,
	const FSignAndEmbedToOptions& InOptions,
	TOptional<FProvenanceStandardRef> InOverrideStandard
	)
{
	const TOptional<FProvenanceStandardRef> Standard = DataProvenanceSigningDetail::ResolveStandard(InOverrideStandard);
	if (!Standard)
	{
		return MakeError(ESignAndEmbedToWithSettingsErrorCode::SigningNotConfigured);
	}

	return SignAndEmbedTo(InProvenance, Standard->Identifier, {}, InSourceFile, InDestinationFile, InFormat, InOptions);
}

TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError> SignToSidecar(
	IDataProvenance& InProvenance,
	IFileHandle& InContentFile,
	IFileHandle& OutSidecarFile,
	FStringView InFormat,
	const FSignToSidecarOptions& InOptions,
	TOptional<FProvenanceStandardRef> InOverrideStandard
	)
{
	const TOptional<FProvenanceStandardRef> Standard = DataProvenanceSigningDetail::ResolveStandard(InOverrideStandard);
	if (!Standard)
	{
		return MakeError(ESignToSidecarWithSettingsErrorCode::SigningNotConfigured);
	}

	return SignToSidecar(InProvenance, Standard->Identifier, {}, InContentFile, OutSidecarFile, InFormat, InOptions);
}

TValueOrError<FSignAndEmbedToWithSettingsResult, FSignAndEmbedToWithSettingsError> SignAndEmbedTo(
	IDataProvenance& InProvenance,
	FName InStandardIdentifier,
	const Sensitivity::FSensitiveDataStorageArgs& InStorageArgs,
	IFileHandle& InSourceFile,
	IFileHandle& InDestinationFile,
	FStringView InFormat,
	const FSignAndEmbedToOptions& InOptions
	)
{
	using namespace DataProvenanceSigningDetail;

	const TValueOrError<TUniquePtr<FSensitiveSigningSession>, ESignAndEmbedToWithSettingsErrorCode> Session =
		BeginSession<ESignAndEmbedToWithSettingsErrorCode>(
			InProvenance, InStandardIdentifier, InStorageArgs, &ErrorCodeUtils::ToSignAndEmbedToWithSettingsErrorCode
			);
	if (Session.HasError())
	{
		return MakeError(Session.GetError());
	}

	// With stored records, signs into a staged file, so the caller's file never references records that were not committed.
	FSensitiveSigningSession& SensitiveData = *Session.GetValue();
	const TUniquePtr<FStagedExportFile> Staged = SensitiveData.HasStoredData() ? FStagedExportFile::Create() : nullptr;
	if (SensitiveData.HasStoredData() && !Staged)
	{
		return MakeError(ESignAndEmbedToWithSettingsErrorCode::IoError);
	}

	TValueOrError<FSignAndEmbedToResult, FSignAndEmbedError> Signed = InProvenance.SignAndEmbedTo(
		InSourceFile, Staged ? Staged->GetHandle() : InDestinationFile, InFormat, SensitiveData.GetPolicy(), InOptions
		);
	if (Signed.HasError())
	{
		return MakeError(ErrorCodeUtils::ToSignAndEmbedToWithSettingsErrorCode(Signed.GetError().ErrorCode));
	}

	FSignAndEmbedToResult Result = Signed.StealValue();
	const TOptional<ESignAndEmbedToWithSettingsErrorCode> PublishError = CommitAndPublish<ESignAndEmbedToWithSettingsErrorCode>(
		SensitiveData, Staged.Get(), InDestinationFile, Result.PendingRollForward.Get()
		);
	if (PublishError)
	{
		return MakeError(*PublishError);
	}

	return MakeValue(FSignAndEmbedToWithSettingsResult{ .Signed = MoveTemp(Result), .SensitiveData = GetOutcome(SensitiveData) });
}

TValueOrError<FSignToSidecarWithSettingsResult, FSignToSidecarWithSettingsError> SignToSidecar(
	IDataProvenance& InProvenance,
	FName InStandardIdentifier,
	const Sensitivity::FSensitiveDataStorageArgs& InStorageArgs,
	IFileHandle& InContentFile,
	IFileHandle& OutSidecarFile,
	FStringView InFormat,
	const FSignToSidecarOptions& InOptions
	)
{
	using namespace DataProvenanceSigningDetail;

	const TValueOrError<TUniquePtr<FSensitiveSigningSession>, ESignToSidecarWithSettingsErrorCode> Session =
		BeginSession<ESignToSidecarWithSettingsErrorCode>(
			InProvenance, InStandardIdentifier, InStorageArgs, &ErrorCodeUtils::ToSignToSidecarWithSettingsErrorCode
			);
	if (Session.HasError())
	{
		return MakeError(Session.GetError());
	}

	// With stored records, signs into a staged file, so the caller's file never references records that were not committed.
	FSensitiveSigningSession& SensitiveData = *Session.GetValue();
	const TUniquePtr<FStagedExportFile> Staged = SensitiveData.HasStoredData() ? FStagedExportFile::Create() : nullptr;
	if (SensitiveData.HasStoredData() && !Staged)
	{
		return MakeError(ESignToSidecarWithSettingsErrorCode::IoError);
	}

	TValueOrError<FSignToSidecarResult, FSignToSidecarError> Signed = InProvenance.SignToSidecar(
		InContentFile, Staged ? Staged->GetHandle() : OutSidecarFile, InFormat, SensitiveData.GetPolicy(), InOptions
		);
	if (Signed.HasError())
	{
		return MakeError(ErrorCodeUtils::ToSignToSidecarWithSettingsErrorCode(Signed.GetError().ErrorCode));
	}

	FSignToSidecarResult Result = Signed.StealValue();
	const TOptional<ESignToSidecarWithSettingsErrorCode> PublishError = CommitAndPublish<ESignToSidecarWithSettingsErrorCode>(
		SensitiveData, Staged.Get(), OutSidecarFile, Result.PendingRollForward.Get()
		);
	if (PublishError)
	{
		return MakeError(*PublishError);
	}

	return MakeValue(FSignToSidecarWithSettingsResult{ .Signed = MoveTemp(Result), .SensitiveData = GetOutcome(SensitiveData) });
}
}
