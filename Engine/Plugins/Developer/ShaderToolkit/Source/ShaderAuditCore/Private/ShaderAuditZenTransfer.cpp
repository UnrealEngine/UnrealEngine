// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderAuditZenTransfer.h"

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "HAL/FileManager.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace UE::ShaderAudit
{
	bool FShaderAuditZenTransfer::IsValidRelativeFilePath(const FString& RelativeFilePath)
	{
		if (RelativeFilePath.IsEmpty() || !FPaths::IsRelative(RelativeFilePath))
		{
			return false;
		}

		for (const TCHAR Character : RelativeFilePath)
		{
			if (Character == TEXT('\\') || Character == TEXT(':') || Character == TEXT('"') || Character == TEXT('*') || Character == TEXT('?'))
			{
				return false;
			}
		}

		TArray<FString> Segments;
		RelativeFilePath.ParseIntoArray(Segments, TEXT("/"), false);
		for (const FString& Segment : Segments)
		{
			if (Segment.IsEmpty() || Segment == TEXT(".") || Segment == TEXT(".."))
			{
				return false;
			}
		}
		return true;
	}

	TUniquePtr<FShaderAuditZenTransfer> FShaderAuditZenTransfer::Start(
		UE::Zen::Build::FBuildServiceInstance& Service,
		const FShaderAuditZenTransferRequest& Request,
		FString& OutError)
	{
		OutError.Reset();

		if (Service.GetConnectionState() != UE::Zen::Build::FBuildServiceInstance::EConnectionState::ConnectionSucceeded)
		{
			OutError = TEXT("Build service is not connected.");
			return nullptr;
		}

		if (!IsValidRelativeFilePath(Request.RelativeFilePath))
		{
			OutError = FString::Printf(TEXT("Invalid relative file path '%s'."), *Request.RelativeFilePath);
			return nullptr;
		}

		if (Request.StagingRoot.IsEmpty() || Request.Namespace.IsEmpty() || Request.Bucket.IsEmpty())
		{
			OutError = TEXT("Staging root, namespace and bucket are required.");
			return nullptr;
		}

		const FString TransferName = FString::Printf(TEXT("ShaderAudit-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		const FString StagingRoot = FPaths::ConvertRelativePathToFull(Request.StagingRoot);
		const FString StagingDirectory = FPaths::Combine(StagingRoot, TransferName);

		IFileManager& FileManager = IFileManager::Get();
		if (FileManager.DirectoryExists(*StagingDirectory))
		{
			OutError = FString::Printf(TEXT("Staging directory '%s' already exists."), *StagingDirectory);
			return nullptr;
		}
		if (!FileManager.MakeDirectory(*StagingDirectory, true))
		{
			OutError = FString::Printf(TEXT("Failed to create staging directory '%s'."), *StagingDirectory);
			return nullptr;
		}

		TUniquePtr<FShaderAuditZenTransfer> Result(new FShaderAuditZenTransfer());
		Result->StagingDirectory = StagingDirectory;
		Result->ExpectedFilePath = FPaths::Combine(StagingDirectory, Request.RelativeFilePath);
		Result->ExpectedRawSize = Request.ExpectedRawSize;

		// The file may be in any part, and zen downloads only the default part unless told otherwise.
		TArray<FString> PartNames;
		PartNames.Add(TEXT("*"));

		Result->Transfer = Service.StartBuildTransfer(
			Request.BuildId,
			TransferName,
			StagingDirectory,
			Request.Namespace,
			Request.Bucket,
			Request.RelativeFilePath,
			FStringView(),
			FString(),
			TArray<FString>(),
			MoveTemp(PartNames),
			UE::Zen::Build::EBuildTransferRequestFlags::Scavenge);

		return Result;
	}

	FShaderAuditZenTransfer::~FShaderAuditZenTransfer()
	{
		// Cancel() ignores a transfer the engine already finished, so UpdateStatus() still reports Succeeded or Failed.
		Cancel();
		const EShaderAuditZenTransferStatus FinalStatus = UpdateStatus();
		if (FinalStatus == EShaderAuditZenTransferStatus::Succeeded || FinalStatus == EShaderAuditZenTransferStatus::Failed)
		{
			IFileManager::Get().DeleteDirectory(*StagingDirectory, /*RequireExists=*/ false, /*Tree=*/ true);
		}
	}

	bool FShaderAuditZenTransfer::IsFinished() const
	{
		return Status == EShaderAuditZenTransferStatus::Succeeded
			|| Status == EShaderAuditZenTransferStatus::Failed
			|| Status == EShaderAuditZenTransferStatus::Canceled;
	}

	EShaderAuditZenTransferStatus FShaderAuditZenTransfer::UpdateStatus()
	{
		if (IsFinished())
		{
			return Status;
		}

		switch (Transfer.GetStatus())
		{
		case UE::Zen::Build::FBuildServiceInstance::EBuildTransferStatus::Queued:
			Status = EShaderAuditZenTransferStatus::Queued;
			break;
		case UE::Zen::Build::FBuildServiceInstance::EBuildTransferStatus::Active:
			Status = EShaderAuditZenTransferStatus::Active;
			break;
		case UE::Zen::Build::FBuildServiceInstance::EBuildTransferStatus::Canceled:
			Status = EShaderAuditZenTransferStatus::Canceled;
			break;
		case UE::Zen::Build::FBuildServiceInstance::EBuildTransferStatus::Succeeded:
		{
			const int64 FileSize = IFileManager::Get().FileSize(*ExpectedFilePath);
			if (FileSize < 0)
			{
				Status = EShaderAuditZenTransferStatus::Failed;
				Error = FString::Printf(TEXT("Transfer succeeded but '%s' is missing."), *ExpectedFilePath);
			}
			else if (static_cast<uint64>(FileSize) != ExpectedRawSize)
			{
				Status = EShaderAuditZenTransferStatus::Failed;
				Error = FString::Printf(TEXT("Transfer succeeded but '%s' is %lld bytes, expected %llu."), *ExpectedFilePath, FileSize, ExpectedRawSize);
			}
			else
			{
				Status = EShaderAuditZenTransferStatus::Succeeded;
				StagedFilePath = ExpectedFilePath;
			}
			break;
		}
		case UE::Zen::Build::FBuildServiceInstance::EBuildTransferStatus::Failed:
		case UE::Zen::Build::FBuildServiceInstance::EBuildTransferStatus::Invalid:
		default:
			Status = EShaderAuditZenTransferStatus::Failed;
			Error = TEXT("Zen build transfer failed.");
			break;
		}
		return Status;
	}

	bool FShaderAuditZenTransfer::Cancel()
	{
		if (IsFinished())
		{
			return false;
		}

		const UE::Zen::Build::FBuildServiceInstance::EBuildTransferStatus EngineStatus = Transfer.GetStatus();
		if (EngineStatus != UE::Zen::Build::FBuildServiceInstance::EBuildTransferStatus::Queued
			&& EngineStatus != UE::Zen::Build::FBuildServiceInstance::EBuildTransferStatus::Active)
		{
			return false;
		}

		Transfer.RequestCancel();
		Status = EShaderAuditZenTransferStatus::Canceled;
		return true;
	}

	bool FShaderAuditZenTransfer::GetOverallProgress(FString& OutLabel, FString& OutDetail, float& OutPercent) const
	{
		return Transfer.GetOverallProgress(OutLabel, OutDetail, OutPercent);
	}
}
