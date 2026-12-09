// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ArtifactDownloaderEngine.h"

#include <atomic>

#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformMisc.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/Optional.h"
#include "Misc/ScopeLock.h"
#include "Tasks/Task.h"
#include "Templates/UniquePtr.h"
#include "UObject/Class.h"

#include "ArtifactDownloaderLimits.h"
#include "ArtifactDownloaderLog.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace UE::ArtifactDownloader::EnginePrivate
{
/** What happens to body bytes. */
enum class EBodyUse : uint8
{
	/** No byte seen yet. */
	Undecided,
	Write,
	Discard
};

/** A failed write to the part. */
[[nodiscard]] FArtifactError MakeWriteError()
{
	const uint32 OsError = FPlatformMisc::GetLastError();
	return MakeOsError(TEXT("Cannot write the part"), OsError, false);
}

/** One attempt, shared by the game thread and the HTTP callbacks. */
struct FAttempt
{
	FAttempt(const int64 InExpectedSize, const int64 InResumeFrom)
	    : ExpectedSize(InExpectedSize)
	    , ResumeFrom(InResumeFrom)
	    , BytesDone(InResumeFrom)
	{
	}

	/** Status line of the last hop. HTTP thread. */
	void HandleStatus(const int32 StatusCode)
	{
		FScopeLock ScopeLock(&Lock);
		if (BodyUse == EBodyUse::Undecided)
		{
			Status = StatusCode;
		}
	}

	/** Body bytes. HTTP thread. A zero length fails the request. */
	void HandleBody(const void* Data, int64& InOutLength)
	{
		FScopeLock ScopeLock(&Lock);
		if (bCancelled || InOutLength <= 0)
		{
			return;
		}

		if (BodyUse == EBodyUse::Undecided)
		{
			TOptional<FArtifactError> Refusal = Classify();
			if (Refusal.IsSet())
			{
				Refuse(MoveTemp(Refusal.GetValue()));
				return;
			}
			if (!PrepareFile())
			{
				FailWrite(InOutLength);
				return;
			}
			BodyUse = EBodyUse::Write;
		}

		if (BodyUse == EBodyUse::Discard)
		{
			return;
		}

		// Never past the promised size.
		if (InOutLength > ExpectedSize - BytesDone.load())
		{
			Refuse(MakeArtifactError(EArtifactOutcome::Corrupt, FString::Printf(TEXT("Storage sent more than %lld bytes"), ExpectedSize), Status));
			return;
		}
		if (!File.IsValid() || !File->Write(static_cast<const uint8*>(Data), InOutLength))
		{
			FailWrite(InOutLength);
			return;
		}
		BytesDone += InOutLength;
	}

	/** The request ended. HTTP thread. */
	void HandleComplete(const FHttpRequestPtr& DoneRequest, const FHttpResponsePtr& Response)
	{
		FScopeLock ScopeLock(&Lock);
		if (bCancelled)
		{
			return;
		}

		if (BodyUse == EBodyUse::Undecided)
		{
			// No body came: judged by the status alone.
			if (Status <= 0 && Response.IsValid())
			{
				Status = Response->GetResponseCode();
			}
			const TOptional<FArtifactError> Refusal = Status > 0 ? Classify() : TOptional<FArtifactError>();
			Error = Refusal.IsSet() ? Refusal.GetValue() : MakeDrop(DoneRequest);
		}
		else if (BodyUse == EBodyUse::Write && BytesDone.load() != ExpectedSize)
		{
			Error = MakeDrop(DoneRequest);
		}
		bFinished = true;
	}

	const int64 ExpectedSize;
	const int64 ResumeFrom;

	/** Guards every member below it, and every use of the file. */
	FCriticalSection Lock;

	/** Opened and closed on the game thread. */
	TUniquePtr<IFileHandle> File;

	/** Our own Cancel ran. Nothing is written after. */
	bool bCancelled = false;

	int32 Status = 0;
	EBodyUse BodyUse = EBodyUse::Undecided;

	/** Unset when the part is whole. Final once bFinished is set. */
	TOptional<FArtifactError> Error;

	/** Bytes in the part. */
	std::atomic<int64> BytesDone;

	/** The game thread should cancel the request. */
	std::atomic<bool> bAbortWanted = false;

	std::atomic<bool> bFinished = false;

private:
	/** Unset when the reply may be written to the part. By status only. Lock held. */
	TOptional<FArtifactError> Classify() const
	{
		if (Status == 200 || Status == 206)
		{
			return TOptional<FArtifactError>();
		}

		const FString Detail = FString::Printf(TEXT("Storage HTTP %d"), Status);
		if (Status == 429 || Status >= 500)
		{
			return MakeArtifactError(EArtifactOutcome::NetworkFailed, Detail, Status);
		}

		// The link is refused. The job tells a 416 apart by its status.
		return MakeArtifactError(EArtifactOutcome::ServiceError, Detail, Status);
	}

	/** A connection error, a stall, or the HTTP module cancelled the request. Lock held. */
	[[nodiscard]] FArtifactError MakeDrop(const FHttpRequestPtr& DoneRequest) const
	{
		const EHttpFailureReason Reason = DoneRequest.IsValid() ? DoneRequest->GetFailureReason() : EHttpFailureReason::Other;
		return MakeArtifactError(
		    EArtifactOutcome::NetworkFailed, FString::Printf(TEXT("Storage HTTP %d, dropped (%s)"), Status, LexToString(Reason)), Status
		);
	}

	/** Puts the file at the first byte to write. A 200 starts the part again. Lock held. */
	bool PrepareFile()
	{
		if (!File.IsValid())
		{
			return false;
		}
		if (Status == 206)
		{
			return File->Seek(ResumeFrom);
		}
		if (!File->Truncate(0) || !File->Seek(0))
		{
			return false;
		}
		BytesDone = 0;
		return true;
	}

	/** The body is dropped from here on. Lock held. */
	void Refuse(FArtifactError&& Refusal)
	{
		Error = MoveTemp(Refusal);
		BodyUse = EBodyUse::Discard;
		bAbortWanted = true;
	}

	/** Fails the request. Lock held. */
	void FailWrite(int64& InOutLength)
	{
		Error = MakeWriteError();
		BodyUse = EBodyUse::Discard;
		InOutLength = 0;
	}
};

/** Size, then sha256. bCancel is read between chunks. */
FArtifactResult VerifyFile(const FString& Path, const int64 ExpectedSize, const FString& Sha256Hex, const std::atomic<bool>& bCancel)
{
	// Never delivered.
	const FArtifactError Cancelled = MakeArtifactError(EArtifactOutcome::InternalError, TEXT("Verify cancelled"));
	if (bCancel)
	{
		return MakeError(Cancelled);
	}

	const TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Path));
	if (!File.IsValid())
	{
		const uint32 OsError = FPlatformMisc::GetLastError();
		return MakeError(MakeArtifactError(EArtifactOutcome::TargetNotWritable, FString::Printf(TEXT("Cannot open %s, OS error %u"), *Path, OsError)));
	}
	if (File->Size() != ExpectedSize)
	{
		return MakeError(
		    MakeArtifactError(EArtifactOutcome::Corrupt, FString::Printf(TEXT("The file is %lld bytes, not %lld"), File->Size(), ExpectedSize))
		);
	}

	SHA256_CTX Context;
	SHA256_Init(&Context);

	TArray<uint8> Chunk;
	Chunk.SetNumUninitialized(static_cast<int32>(VerifyChunkBytes));
	int64 Left = ExpectedSize;
	while (Left > 0)
	{
		if (bCancel)
		{
			return MakeError(Cancelled);
		}
		const int64 Count = FMath::Min(Left, VerifyChunkBytes);
		if (!File->Read(Chunk.GetData(), Count))
		{
			const uint32 OsError = FPlatformMisc::GetLastError();
			return MakeError(MakeArtifactError(EArtifactOutcome::TargetNotWritable, FString::Printf(TEXT("Cannot read %s, OS error %u"), *Path, OsError)));
		}
		SHA256_Update(&Context, Chunk.GetData(), static_cast<size_t>(Count));
		Left -= Count;
	}

	uint8 Digest[SHA256_DIGEST_LENGTH];
	SHA256_Final(Digest, &Context);

	if (!BytesToHexLower(Digest, SHA256_DIGEST_LENGTH).Equals(Sha256Hex, ESearchCase::IgnoreCase))
	{
		return MakeError(MakeArtifactError(EArtifactOutcome::Corrupt, TEXT("The sha256 does not match")));
	}
	return MakeValue();
}
} // namespace UE::ArtifactDownloader::EnginePrivate

/** Shared with the worker thread. */
struct FArtifactVerifyHandle::FState
{
	/** The worker stops at the next chunk. */
	std::atomic<bool> bCancel = false;

	/** Game thread only. */
	bool bRunning = true;

	UE::Tasks::FTask Task;
};

/** Shared with the ticker, so a callback may destroy the engine. */
struct FArtifactDownloaderEngine::FImpl : public TSharedFromThis<FArtifactDownloaderEngine::FImpl, ESPMode::ThreadSafe>
{
	using FAttempt = UE::ArtifactDownloader::EnginePrivate::FAttempt;

	FArtifactResult Start(const FArtifactDownloaderSpec& Spec, FOnArtifactEngineProgress&& InOnProgress, FOnArtifactEngineResult&& InOnResult)
	{
		using namespace UE::ArtifactDownloader;

		const bool bGoodSpec = !Spec.PartPath.IsEmpty() && Spec.ExpectedSize > 0 && Spec.ResumeFrom >= 0 && Spec.ResumeFrom < Spec.ExpectedSize;
		if (Attempt.IsValid() || !bGoodSpec)
		{
			return MakeError(MakeArtifactError(EArtifactOutcome::InternalError, TEXT("Download not started: one is running, or the spec is bad")));
		}

		// Never truncated here: the part stays as it is until a reply is accepted.
		TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*Spec.PartPath, true, true));
		if (!File.IsValid())
		{
			const uint32 OsError = FPlatformMisc::GetLastError();
			return MakeError(MakeOsError(FString::Printf(TEXT("Cannot open %s"), *Spec.PartPath), OsError, false));
		}
		if (Spec.ResumeFrom > 0 && File->Size() != Spec.ResumeFrom)
		{
			return MakeError(MakeArtifactError(
			    EArtifactOutcome::InternalError, FString::Printf(TEXT("The part is %lld bytes, not %lld"), File->Size(), Spec.ResumeFrom)
			));
		}

		const TSharedRef<FAttempt, ESPMode::ThreadSafe> NewAttempt = MakeShared<FAttempt, ESPMode::ThreadSafe>(Spec.ExpectedSize, Spec.ResumeFrom);
		const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> NewRequest = FHttpModule::Get().CreateRequest();
		NewAttempt->File = MoveTemp(File);

		// No Authorization header: the token never goes to storage.
		NewRequest->SetVerb(TEXT("GET"));
		NewRequest->SetURL(Spec.Url);
		NewRequest->SetHeader(TEXT("Accept-Encoding"), TEXT("identity"));
		if (Spec.ResumeFrom > 0)
		{
			NewRequest->SetHeader(TEXT("Range"), FString::Printf(TEXT("bytes=%lld-"), Spec.ResumeFrom));
		}

		// 0: no limit on the whole request.
		NewRequest->SetTimeout(0.f);
		NewRequest->SetActivityTimeout(GetLimits().ActivityTimeoutSeconds);

		// The status arrives before the first body bytes.
		NewRequest->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
		NewRequest->OnStatusCodeReceived().BindLambda(
		    [NewAttempt](FHttpRequestPtr, int32 StatusCode)
		    {
			    NewAttempt->HandleStatus(StatusCode);
		    }
		);
		NewRequest->OnProcessRequestComplete().BindLambda(
		    [NewAttempt](FHttpRequestPtr DoneRequest, FHttpResponsePtr Response, bool bConnected)
		    {
			    NewAttempt->HandleComplete(DoneRequest, Response);
		    }
		);
		const bool bStreamSet = NewRequest->SetResponseBodyReceiveStreamDelegateV2(
		    FHttpRequestStreamDelegateV2::CreateLambda(
		        [NewAttempt](void* Data, int64& InOutLength)
		        {
			        NewAttempt->HandleBody(Data, InOutLength);
		        }
		    )
		);

		// Origin only: the rest of the link is secret.
		Host = GetUrlOriginForLog(Spec.Url);

		if (!bStreamSet || !NewRequest->ProcessRequest())
		{
			NewRequest->OnStatusCodeReceived().Unbind();
			NewRequest->OnProcessRequestComplete().Unbind();
			UE_LOGF(LogArtifactDownloader, Warning, "Download from '%ls' could not start.", *Host);
			return MakeError(MakeArtifactError(EArtifactOutcome::NetworkFailed, TEXT("Download could not start")));
		}

		Attempt = NewAttempt;
		Request = NewRequest;
		OnProgress = MoveTemp(InOnProgress);
		OnResult = MoveTemp(InOnResult);
		ReportedBytes = Spec.ResumeFrom;
		bAbortSent = false;

		TWeakPtr<FImpl, ESPMode::ThreadSafe> WeakThis = AsShared();
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(
		    TEXT("FArtifactDownloaderEngine"),
		    0.f,
		    [WeakThis, NewAttempt](float)
		    {
			    const TSharedPtr<FImpl, ESPMode::ThreadSafe> This = WeakThis.Pin();
			    return This.IsValid() && This->Tick(NewAttempt);
		    }
		);

		UE_LOGF(LogArtifactDownloader, Log, "Download from '%ls' started at byte %lld of %lld.", *Host, Spec.ResumeFrom, Spec.ExpectedSize);
		return MakeValue();
	}

	void Cancel()
	{
		if (!Attempt.IsValid())
		{
			return;
		}

		int64 PartSize = 0;
		{
			// Waits for a write in flight. None starts after.
			FScopeLock ScopeLock(&Attempt->Lock);
			Attempt->bCancelled = true;
			PartSize = Attempt->BytesDone.load();
			Attempt->File.Reset();
		}
		Request->CancelRequest();
		FTSTicker::RemoveTicker(TickerHandle);
		UE_LOGF(LogArtifactDownloader, Log, "Download from '%ls' cancelled at byte %lld.", *Host, PartSize);
		Forget();
	}

	/** Once a frame while an attempt runs. False ends the ticker. */
	bool Tick(const TSharedRef<FAttempt, ESPMode::ThreadSafe>& Running)
	{
		if (Attempt != Running)
		{
			return false;
		}

		// Read first, so the last bytes are counted.
		const bool bFinished = Running->bFinished;
		if (Running->bAbortWanted && !bAbortSent && !bFinished)
		{
			// A refused reply. Its body is not worth the wait.
			bAbortSent = true;
			Request->CancelRequest();
		}

		const int64 Bytes = Running->BytesDone.load();
		if (Bytes != ReportedBytes)
		{
			ReportedBytes = Bytes;
			const FOnArtifactEngineProgress Progress = OnProgress;
			Progress.ExecuteIfBound(Bytes);
			if (Attempt != Running)
			{
				// The callback cancelled.
				return false;
			}
		}

		if (!bFinished)
		{
			return true;
		}
		Finish(Running);
		return false;
	}

	/** Closes the part, logs and reports. */
	void Finish(const TSharedRef<FAttempt, ESPMode::ThreadSafe>& Done)
	{
		using namespace UE::ArtifactDownloader::EnginePrivate;

		TOptional<FArtifactError> Error;
		int32 Status = 0;
		int64 PartSize = 0;
		{
			FScopeLock ScopeLock(&Done->Lock);
			Error = Done->Error;
			Status = Done->Status;
			if (Done->File.IsValid())
			{
				if (!Error.IsSet() && !Done->File->Flush())
				{
					Error = MakeWriteError();
				}
				PartSize = Done->File->Size();
				Done->File.Reset();
			}
		}

		if (!Error.IsSet())
		{
			UE_LOGF(LogArtifactDownloader, Log, "Download from '%ls' complete: HTTP %d, %lld bytes.", *Host, Status, PartSize);
		}
		else
		{
			const FString Line = FString::Printf(
			    TEXT("Download from '%s' ended: %s, %s, part %lld of %lld bytes."),
			    *Host,
			    *UEnum::GetValueAsString(Error->Code),
			    *Error->Detail,
			    PartSize,
			    Done->ExpectedSize
			);

			// A drop is retried, the rest say something is wrong.
			if (Error->Code == EArtifactOutcome::NetworkFailed)
			{
				UE_LOGF(LogArtifactDownloader, Log, "%ls", *Line);
			}
			else
			{
				UE_LOGF(LogArtifactDownloader, Warning, "%ls", *Line);
			}
		}

		// The callback may start the next attempt.
		const FOnArtifactEngineResult ResultCallback = MoveTemp(OnResult);
		Forget();
		if (Error.IsSet())
		{
			ResultCallback.ExecuteIfBound(FArtifactResult(MakeError(MoveTemp(Error.GetValue()))));
		}
		else
		{
			ResultCallback.ExecuteIfBound(FArtifactResult(MakeValue()));
		}
	}

	void Forget()
	{
		Attempt.Reset();
		Request.Reset();
		TickerHandle.Reset();
		OnProgress.Unbind();
		OnResult.Unbind();
		ReportedBytes = 0;
		bAbortSent = false;
	}

	/** Set while an attempt runs. */
	TSharedPtr<FAttempt, ESPMode::ThreadSafe> Attempt;
	FHttpRequestPtr Request;
	FTSTicker::FDelegateHandle TickerHandle;
	FOnArtifactEngineProgress OnProgress;
	FOnArtifactEngineResult OnResult;

	/** Scheme, host and port of the link, for the log. */
	FString Host;

	/** Last value given to OnProgress. */
	int64 ReportedBytes = 0;

	bool bAbortSent = false;
};

bool FArtifactVerifyHandle::IsRunning() const
{
	return State.IsValid() && State->bRunning;
}

void FArtifactVerifyHandle::Cancel()
{
	if (State.IsValid())
	{
		State->bCancel = true;
		State->bRunning = false;
	}
}

void FArtifactVerifyHandle::CancelAndWait()
{
	Cancel();
	if (State.IsValid())
	{
		State->Task.Wait();
	}
}

FArtifactDownloaderEngine::FArtifactDownloaderEngine()
    : Impl(MakeShared<FImpl, ESPMode::ThreadSafe>())
{
}

FArtifactDownloaderEngine::~FArtifactDownloaderEngine()
{
	Cancel();
}

FArtifactResult FArtifactDownloaderEngine::Start(const FArtifactDownloaderSpec& Spec, FOnArtifactEngineProgress OnProgress, FOnArtifactEngineResult OnResult)
{
	return Impl->Start(Spec, MoveTemp(OnProgress), MoveTemp(OnResult));
}

void FArtifactDownloaderEngine::Cancel()
{
	Impl->Cancel();
}

bool FArtifactDownloaderEngine::IsRunning() const
{
	return Impl->Attempt.IsValid();
}

int64 FArtifactDownloaderEngine::GetBytesDone() const
{
	return Impl->Attempt.IsValid() ? Impl->Attempt->BytesDone.load() : 0;
}

FArtifactVerifyHandle FArtifactDownloaderEngine::VerifyAsync(const FString& Path, const int64 ExpectedSize, const FString& Sha256Hex, FOnArtifactEngineResult OnDone)
{
	using namespace UE::ArtifactDownloader::EnginePrivate;

	FArtifactVerifyHandle Handle;
	Handle.State = MakeShared<FArtifactVerifyHandle::FState, ESPMode::ThreadSafe>();

	const TSharedRef<FArtifactVerifyHandle::FState, ESPMode::ThreadSafe> State = Handle.State.ToSharedRef();
	State->Task = UE::Tasks::Launch(
	    TEXT("ArtifactDownloaderVerify"),
	    [State, Path, ExpectedSize, Sha256Hex, OnDone = MoveTemp(OnDone)]() mutable
	    {
		    const FArtifactResult Result = VerifyFile(Path, ExpectedSize, Sha256Hex, State->bCancel);

		    // The delegate goes back to the game thread even when cancelled.
		    FTSTicker::GetCoreTicker().AddTicker(
		        TEXT("FArtifactDownloaderEngine::VerifyAsync"),
		        0.f,
		        [State, Result, OnDone = MoveTemp(OnDone)](float)
		        {
			        if (!State->bCancel)
			        {
				        State->bRunning = false;
				        OnDone.ExecuteIfBound(Result);
			        }
			        return false;
		        }
		    );
	    },
	    UE::Tasks::ETaskPriority::BackgroundNormal
	);
	return Handle;
}
