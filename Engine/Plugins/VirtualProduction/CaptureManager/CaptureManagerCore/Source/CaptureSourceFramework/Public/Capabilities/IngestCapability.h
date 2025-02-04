// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceCapability.h"

#include "Templates/ValueOrError.h"

#include "CaptureManagerTakeMetadata.h"

#include "Async/ManagedDelegate.h"

namespace UE::CaptureManager
{

class CAPTURESOURCEFRAMEWORK_API FIngestCapabilityError
{
public:

	enum ECode
	{
		Ok = 0,
		AbortedByUser = 1,
		InternalError = 2
	};

	FIngestCapabilityError(ECode InCode, FString InMessage);

	ECode GetCode() const;
	const FString& GetMessage() const;

private:

	ECode Code;
	FString Message;
};

using FTakeId = int32;

struct FTakeBaseEvent : public FCaptureEvent
{
	FTakeBaseEvent(FTakeId InTakeId, FString InName)
		: FCaptureEvent(MoveTemp(InName))
		, TakeId(InTakeId)
	{
	}

	FTakeId TakeId;
};

struct CAPTURESOURCEFRAMEWORK_API FTakeAddedEvent : public FTakeBaseEvent
{
	static const FString Name;

	explicit FTakeAddedEvent(FTakeId InTakeId)
		: FTakeBaseEvent(InTakeId, Name)
	{
	}
};

struct CAPTURESOURCEFRAMEWORK_API FTakeUpdatedEvent : public FTakeBaseEvent
{
	static const FString Name;

	explicit FTakeUpdatedEvent(FTakeId InTakeId)
		: FTakeBaseEvent(InTakeId, Name)
	{
	}
};

struct CAPTURESOURCEFRAMEWORK_API FTakeRemovedEvent : public FTakeBaseEvent
{
	static const FString Name;

	explicit FTakeRemovedEvent(FTakeId InTakeId)
		: FTakeBaseEvent(InTakeId, Name)
	{
	}
};

// Corresponds to the MediaSample::EMediaTexturePixelFormat
enum class EImagePixelFormat
{
	Undefined = -1,
	U8_RGB = 0,
	U8_BGR,
	U8_RGBA,
	U8_BGRA,
	U8_I444,
	U8_I420,
	U8_NV12,
	U8_Mono,
	U16_Mono,
	F_Mono,

	Default = U8_RGB
};

struct FIngestOptions
{
	struct FVideo
	{
		FString FileNamePrefix;
		FString Format;
		EImagePixelFormat PixelFormat;
	};

	struct FAudio
	{
		FString FileNamePrefix;
		FString Format;
	};

	FString Location;
	FVideo Video;
	FAudio Audio;
};

class CAPTURESOURCEFRAMEWORK_API FImportTakeCmd : public FCommandBase
{
public:
	static const FString Name;

	using FProcessProgressReporter = TManagedDelegate<FTakeId, double>;
	using FProcessFinished = TManagedDelegate<FTakeId, TValueOrError<void, FIngestCapabilityError>>;

	FImportTakeCmd(FIngestOptions InIngestOptions,
				   FProcessProgressReporter InProgressReporter,
				   FProcessFinished InProcessFinished);

	FIngestOptions IngestOptions;
	FProcessProgressReporter ProgressReporter;
	FProcessFinished ProcessFinished;
};

class CAPTURESOURCEFRAMEWORK_API FUpdateTakeListCmd : public FCommandBase
{
public:

	static const FString Name;

	using FCallback = TManagedDelegate<TArray<FTakeId>>;

	FUpdateTakeListCmd(FCallback InCallback);

	FCallback Callback;
};

class CAPTURESOURCEFRAMEWORK_API FIngestCapabilityBase : public FCaptureSourceCapability
{
public:

	class CAPTURESOURCEFRAMEWORK_API FTakeProcessHandle
	{
	public:

		FTakeProcessHandle() = default;
		FTakeProcessHandle(FIngestCapabilityBase* InOwner, FTakeId InId);

		void Cancel();

	private:

		FIngestCapabilityBase* Owner;
		FTakeId Id;
	};

	static const FString Name;

	static const FString CancelCmd;

	static const FString Id;

	FIngestCapabilityBase();

	virtual ~FIngestCapabilityBase() = default;

	virtual FTakeProcessHandle ImportTakeAsync(FTakeId InTakeId,
											   FIngestOptions InIngestOptions,
											   FImportTakeCmd::FProcessFinished InProcessFinished,
											   FImportTakeCmd::FProcessProgressReporter InProcessProgressReported) = 0;

	virtual void UpdateTakeListAsync(FUpdateTakeListCmd::FCallback InUpdateTakeListCallback) = 0;

	FTakeId AddTakeMetadata(FTakeMetadata InTakeInfo);
	void RemoveTakeMetadata(FTakeId InTakeId);
	void UpdateTakeMetadata(FTakeId InTakeId, FTakeMetadata InTakeInfo);
	TOptional<FTakeMetadata> GetTakeMetadata(FTakeId InTakeId) const;
	TArray<FTakeId> GetTakeIds() const;

	void PublishTakeAddedEvent(FTakeId InTakeId);
	void PublishTakeUpdatedEvent(FTakeId InTakeId);
	void PublishTakeRemovedEvent(FTakeId InTakeId);

protected:

	virtual void Cancel(FTakeId InId) = 0;

	mutable FCriticalSection Mutex;
	TMap<FTakeId, FTakeMetadata> Takes;

private:

	std::atomic<FTakeId> CurrentTakeId;
};

class CAPTURESOURCEFRAMEWORK_API FIngestCapability : public FIngestCapabilityBase
{
public:

	FIngestCapability();

	FTakeProcessHandle ImportTakeAsync(FTakeId InTakeId,
									   FIngestOptions InIngestOptions,
									   FImportTakeCmd::FProcessFinished InProcessFinished,
									   FImportTakeCmd::FProcessProgressReporter InProcessProgressReported) override;
	void UpdateTakeListAsync(FUpdateTakeListCmd::FCallback InUpdateTakeListCallback) override;

	void SetImportTakeHandler(FCommandHandler InCommandHandler);
	void SetUpdateTakeListHandler(FCommandHandler InCommandHandler);
	void SetCancelHandler(FCommandHandler InCommandHandler);

private:

	void Cancel(FTakeId InTakeId);
};

}