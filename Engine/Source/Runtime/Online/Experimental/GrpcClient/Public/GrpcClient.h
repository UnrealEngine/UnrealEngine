// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GrpcClientModule.h"
#include "Containers/Ticker.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"

THIRD_PARTY_INCLUDES_START
#undef verify
#include <grpcpp/grpcpp.h>
#include <grpcpp/support/client_callback.h>
THIRD_PARTY_INCLUDES_END

enum class EGrpcStatus
{
	Ok,
	Cancelled,
	Unknown,
	InvalidArgument,
	DeadlineExceeded,
	NotFound,
	AlreadyExists,
	PermissionDenied,
	ResourceExhausted,
	FailedPrecondition,
	Aborted,
	OutOfRange,
	Unimplemented,
	Internal,
	Unavailable,
	DataLoss,
	Unauthenticated
};

GRPCCLIENT_API const TCHAR* LexToString(EGrpcStatus);

class FGrpcBaseCall;
class FGrpcClientCall;
template<class T> class FGrpcUnaryClientCall;
template<class T> class FGrpcStreamingClientCall;
template<class W, class R> class FGrpcBidirectionalClientCall;

struct FGrpcTag
{
	FGrpcClientCall* Call;
};

class FGrpcAsyncManager 
	: public FRunnable
	, public FTSTickerObjectBase
{
public:
	FGrpcAsyncManager();

	void Start();

	GRPCCLIENT_API grpc::CompletionQueue& GetCompletionQueue();

	//~ Begin FRunnable Interface
	virtual uint32 Run() override;
	virtual void Stop() override;
	virtual void Exit() override;
	//~ End FRunnable Interface

	//~ Begin FTSTickerObjectBase interface
	virtual bool Tick(float DeltaTime) override;
	//~ End FTSTickerObjectBase interface

protected:
	bool bIsRunning = false;
	grpc::CompletionQueue CompletionQueue;
	TUniquePtr<FRunnableThread> Thread;

	TMap<void*, TSharedPtr<FGrpcBaseCall>> ActiveCalls;

private:
	void HandleNext(void* Tag, bool bOk);

	friend class FGrpcClientCall;
};

// TODO: Do we need a base call or can that be FGrpcClientCall ?
class FGrpcBaseCall
	: public TSharedFromThis<FGrpcBaseCall>
{
public:
	virtual ~FGrpcBaseCall() = default;

protected:
	virtual void HandleNext(void* Tag, bool bOk) = 0;

	friend class FGrpcAsyncManager;
};

class FGrpcClientCall
	: public FGrpcBaseCall
{
public:
	/** Create a unary client call (using grpc::ClientAsyncResponseReader) */
	template<class T>
	static TSharedPtr<FGrpcUnaryClientCall<T>>Create(
		FGrpcUnaryClientCall<T>::FPrepareFunction PrepareFn,
		FGrpcUnaryClientCall<T>::FResponseDelegate ResponseDelegate)
	{
		return MakeShared<FGrpcUnaryClientCall<T>>(
			PrepareFn,
			ResponseDelegate
		);
	}

	/** Create a streaming client call (using grpc::ClientAsyncReader) */
	template<class T>
	static TSharedPtr<FGrpcStreamingClientCall<T>>Create(
		FGrpcStreamingClientCall<T>::FPrepareFunction PrepareFn,
		FGrpcStreamingClientCall<T>::FReadDelegate  ReadDelegate,
		FGrpcStreamingClientCall<T>::FDoneDelegate  DoneDelegate)
	{
		return MakeShared<FGrpcStreamingClientCall<T>>(
			PrepareFn,
			ReadDelegate,
			DoneDelegate
		);
	}


	/** Create a bidirectional client call (using grpc::ClientAsyncReadWriter) */
	template<class W, class R>
	static TSharedPtr<FGrpcBidirectionalClientCall<W, R>>Create(
		FGrpcBidirectionalClientCall<W, R>::FPrepareFunction PrepareFn,
		FGrpcBidirectionalClientCall<W, R>::ResponseDelegate ResponseDelegate,
		FGrpcBidirectionalClientCall<W, R>::DoneDelegate DoneDelegate)
	{
		return MakeShared<FGrpcBidirectionalClientCall<W, R>>(
			PrepareFn,
			ResponseDelegate,
			DoneDelegate
		);
	}

	virtual void StartCall() = 0;
	
	virtual void Cancel()
	{
		Context.TryCancel();
	}

protected:
	FGrpcClientCall()
		: GrpcManager(FGrpcClientModule::Get().GetGrpcManager()) 
	{
	}

	void RegisterCall()
	{
		GrpcManager->ActiveCalls.Add((void*)this, AsShared());
	}

	void UnregisterCall()
	{
		GrpcManager->ActiveCalls.Remove((void*)this);
	}

	virtual void HandleNext(void* Tag, bool bOk) = 0;

	EGrpcStatus MapStatus(const grpc::Status& Status)
	{
		EGrpcStatus OutStatus;
		switch (Status.error_code())
		{
		case grpc::StatusCode::OK:
			OutStatus = EGrpcStatus::Ok;
			break;

		case grpc::StatusCode::CANCELLED:
			OutStatus = EGrpcStatus::Cancelled;
			break;

		case grpc::StatusCode::UNKNOWN:
			OutStatus = EGrpcStatus::Unknown;
			break;

		case grpc::StatusCode::INVALID_ARGUMENT:
			OutStatus = EGrpcStatus::InvalidArgument;
			break;

		case grpc::StatusCode::DEADLINE_EXCEEDED:
			OutStatus = EGrpcStatus::DeadlineExceeded;
			break;
			
		case grpc::StatusCode::NOT_FOUND:
			OutStatus = EGrpcStatus::NotFound;
			break;
			
		case grpc::StatusCode::ALREADY_EXISTS:
			OutStatus = EGrpcStatus::AlreadyExists;
			break;
			
		case grpc::StatusCode::PERMISSION_DENIED:
			OutStatus = EGrpcStatus::PermissionDenied;
			break;
			
		case grpc::StatusCode::RESOURCE_EXHAUSTED:
			OutStatus = EGrpcStatus::ResourceExhausted;
			break;
			
		case grpc::StatusCode::FAILED_PRECONDITION:
			OutStatus = EGrpcStatus::FailedPrecondition;
			break;
			
		case grpc::StatusCode::ABORTED:
			OutStatus = EGrpcStatus::Aborted;
			break;
			
		case grpc::StatusCode::OUT_OF_RANGE:
			OutStatus = EGrpcStatus::OutOfRange;
			break;
			
		case grpc::StatusCode::UNIMPLEMENTED:
			OutStatus = EGrpcStatus::Unimplemented;
			break;
			
		case grpc::StatusCode::INTERNAL:
			OutStatus = EGrpcStatus::Internal;
			break;
			
		case grpc::StatusCode::UNAVAILABLE:
			OutStatus = EGrpcStatus::Unavailable;
			break;
			
		case grpc::StatusCode::DATA_LOSS:
			OutStatus = EGrpcStatus::DataLoss;
			break;
			
		case grpc::StatusCode::UNAUTHENTICATED:
			OutStatus = EGrpcStatus::Unauthenticated;
			break;

		default:
			UE_LOG(LogTemp, Warning, TEXT("Grpc Received unmapped status: %d"), Status.error_code());
			OutStatus = EGrpcStatus::Unknown;
		}

		return OutStatus;
	}

	TSharedRef<FGrpcAsyncManager> GrpcManager;
	grpc::ClientContext Context;

	friend class FGrpcAsyncManager;
};

template<class T>
class FGrpcUnaryClientCall
	: public FGrpcClientCall
{
public:
	using FPrepareFunction = TFunction<std::unique_ptr<grpc::ClientAsyncResponseReader<T>>(grpc::ClientContext&, grpc::CompletionQueue&)>;

	using FResponseDelegate = TTSDelegate<void(const EGrpcStatus&, TUniquePtr<const T>)>;

	FGrpcUnaryClientCall(
		FPrepareFunction PrepareFn,
		FResponseDelegate InResponseDelegate)
		: Reader(TUniquePtr<grpc::ClientAsyncResponseReader<T>>(
			PrepareFn(Context, FGrpcClientModule::Get().GetGrpcManager()->GetCompletionQueue()).release()))
		, ResponseDelegate(InResponseDelegate)
	{
	}

	virtual void StartCall() override
	{
		this->RegisterCall();

		// TODO: Think about how we should expose deadlines
		// Context.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(30000));

		Reader->StartCall();
		Reader->Finish(Response.Get(), &Status, (void*)&FinishTag);
	}

protected:
	virtual void HandleNext(void* Tag, bool bOk) override
	{
		UE_CLOG(Status.error_code() != grpc::StatusCode::OK, LogGrpcClient, Warning, TEXT("Status=%s ErrorMessage=[%hs] ErrorDetails=[%hs]"),
			LexToString(MapStatus(Status)), Status.error_message().c_str(), Status.error_details().c_str());

		ResponseDelegate.ExecuteIfBound(MapStatus(Status), MoveTemp(Response));
		UnregisterCall();
	}

	FGrpcTag FinishTag{this};

	TUniquePtr<grpc::ClientAsyncResponseReader<T>> Reader;
	FResponseDelegate ResponseDelegate;

	grpc::Status Status;
	TUniquePtr<T> Response = MakeUnique<T>();

	friend class FGrpcClientCall;
};

template<class T>
class FGrpcStreamingClientCall
	: public FGrpcClientCall
{
public:
	using FPrepareFunction = TFunction<std::unique_ptr<grpc::ClientAsyncReader<T>>(grpc::ClientContext&, grpc::CompletionQueue&)>;

	using FReadDelegate = TTSDelegate<void(TUniquePtr<const T>)>;
	using FDoneDelegate = TTSDelegate<void(const EGrpcStatus&)>;

	FGrpcStreamingClientCall(
		FPrepareFunction PrepareFn,
		FReadDelegate ReadDelegate,
		FDoneDelegate DoneDelegate)
		: Reader(TUniquePtr<grpc::ClientAsyncReader<T>>(
			PrepareFn(Context, FGrpcClientModule::Get().GetGrpcManager()->GetCompletionQueue()).release()))
		, ReadDelegate(ReadDelegate)
		, DoneDelegate(DoneDelegate)
	{
	}

	virtual void StartCall() override
	{
		this->RegisterCall();

		// TODO: Think about how we should expose deadlines
		// Context.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(30000));

		Reader->StartCall((void*)&StartTag);
	}

protected:
	virtual void HandleNext(void* Tag, bool bOk) override
	{
		// Start complete, start reading
		if (Tag == (void*)&StartTag)
		{
			check(Response.IsValid());
			Reader->Read(Response.Get(), (void*)&ReadTag);
			return;
		} 
		
		// Received empty Read
		if (Tag == (void*)&ReadTag && !bOk)
		{
			Reader->Finish(&Status, (void*)&FinishTag);
			return;
		}

		// Received Read response
		if (Tag == (void*)&ReadTag)
		{
			ReadDelegate.ExecuteIfBound(MoveTemp(Response));

			// Prepare the next read
			Response.Reset(new T);
			Reader->Read(Response.Get(), (void*)&ReadTag);
			return;
		}

		if (Tag == (void*)&FinishTag)
		{
			UE_CLOG(Status.error_code() != grpc::StatusCode::OK, LogGrpcClient, Warning, TEXT("Status=%s ErrorMessage=[%hs] ErrorDetails=[%hs]"),
				LexToString(MapStatus(Status)), Status.error_message().c_str(), Status.error_details().c_str());

			DoneDelegate.ExecuteIfBound(this->MapStatus(Status));

			this->UnregisterCall();
			return;
		}

		UE_LOG(LogGrpcClient, Warning, TEXT("Received unexpected tag: %x"), Tag);
	}

	FGrpcTag StartTag{this};
	FGrpcTag ReadTag{this};
	FGrpcTag FinishTag{this};

	TUniquePtr<grpc::ClientAsyncReader<T>> Reader;
	FReadDelegate ReadDelegate;
	FDoneDelegate DoneDelegate;

	grpc::Status Status;
	TUniquePtr<T> Response = MakeUnique<T>();

	friend class FGrpcClientCall;
};

template<class W, class R>
class FGrpcBidirectionalClientCall
	: public FGrpcClientCall
{
public:
	using FPrepareFunction = TFunction<std::unique_ptr<grpc::ClientAsyncReaderWriter<W, R>>(grpc::ClientContext&, grpc::CompletionQueue&)>;

	using FReadDelegate = TTSDelegate<void(TUniquePtr<const R>)>;
	using FDoneDelegate = TTSDelegate<void(const EGrpcStatus&)>;

	FGrpcBidirectionalClientCall(
		FPrepareFunction PrepareFn,
		FReadDelegate ReadDelegate,
		FDoneDelegate DoneDelegate)
		: RW(TUniquePtr<grpc::ClientAsyncReaderWriter<W, R>>(
			PrepareFn(Context, FGrpcClientModule::Get().GetGrpcManager()->GetCompletionQueue()).release()))
		, ReadDelegate(ReadDelegate)
		, DoneDelegate(DoneDelegate)
	{
	}

	virtual void StartCall() override
	{
		this->RegisterCall();

		// TODO: Think about how we should expose deadlines
		// Context.set_deadline(std::chrono::system_clock::now() + std::chrono::milliseconds(30000));

		RW->StartCall((void*)&StartTag);
	}

	void Write(const W& Msg)
	{
		RW->Write(Msg, (void*)&WriteTag);
	}

	void Write(const W& Msg, grpc::WriteOptions WriteOptions)
	{
		RW->Write(Msg, WriteOptions, (void*)&WriteTag);
	}

	void WritesDone()
	{
		RW->WritesDone((void*)&WritesDoneTag);
	}

protected:
	virtual void HandleNext(void* Tag, bool bOk) override
	{
		// Start complete, start reading
		if (Tag == (void*)&StartTag)
		{
			RW->Read(Response.Get(), (void*)&ReadTag);
			return;
		} 
		
		// Received empty Read, server is done
		if (Tag == (void*)&ReadTag && !bOk)
		{
			RW->Finish(&Status, (void*)&FinishTag);
			return;
		}

		// Received Read response
		if (Tag == (void*)&ReadTag)
		{
			ReadDelegate.ExecuteIfBound(MoveTemp(Response));

			// Prepare the next read
			Response.Reset(new R);
			RW->Read(Response.Get(), (void*)&ReadTag);
			return;
		}

		if (Tag == (void*)&WriteTag)
		{
			// ...
			// TODO: callbacks for write?
			return;
		}

		// Complete the call and call Done delegate
		if (Tag == (void*)&FinishTag)
		{
			UE_CLOG(Status.error_code() != grpc::StatusCode::OK, LogGrpcClient, Warning, TEXT("Status=%s ErrorMessage=[%hs] ErrorDetails=[%hs]"),
				LexToString(MapStatus(Status)), Status.error_message().c_str(), Status.error_details().c_str());

			DoneDelegate.ExecuteIfBound(this->MapStatus(Status));

			this->UnregisterCall();
			return;
		}

		UE_LOG(LogGrpcClient, Warning, TEXT("Received unexpected tag: %x"), Tag);
	}

	FGrpcTag StartTag{this};
	FGrpcTag ReadTag{this};
	FGrpcTag WriteTag{this};
	FGrpcTag WritesDoneTag{this};
	FGrpcTag FinishTag{this};

	TUniquePtr<grpc::ClientAsyncReaderWriter<W, R>> RW;
	FReadDelegate ReadDelegate;
	FDoneDelegate DoneDelegate;

	grpc::Status Status;
	TUniquePtr<R> Response = MakeUnique<R>();

	friend class FGrpcClientCall;
};
