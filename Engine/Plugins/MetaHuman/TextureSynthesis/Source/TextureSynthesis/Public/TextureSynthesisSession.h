// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Future.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringView.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "ImageCore.h"
#include "Internationalization/Text.h"
#include "Misc/NotNull.h"
#include "Misc/Optional.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "TextureSynthesisTypes.h"
#include "UObject/NameTypes.h"
#include "UObject/StrongObjectPtr.h"

#define UE_API TEXTURESYNTHESIS_API

class UTextureSynthesisConfig;

namespace UE::TextureSynthesis
{
class FTextureRequestTask;
class FTextureSynthesisGPUImage;
class IResourceSource;
class ITextureSynthesisModel;

/** Where a request's outputs are delivered (FTextureSynthesisSession::StartTextureSynthesisRequestAsync). */
enum class ETextureSynthesisOutputMemory : uint8
{
	/** Every output as an FImage. */
	CPU,
	/**
	 * Outputs that the model makes on the GPU stay there as GPU images, read back only when the host asks for them; the
	 * others are FImages. A process or model that cannot keep them on the GPU gives FImages.
	 */
	GPUWhenAvailable,
};

/**
 * What a texture synthesis request produced: one image per requested output, or why there is none. Each output is in
 * Images or, for a GPUWhenAvailable request, in GPUImages; ReadBackAsync gives a result with all of them in Images.
 */
struct FTextureSynthesisResult
{
	/** The images on the CPU, keyed by the output name (an entry name of the model's outputs enum). */
	TMap<FName, FImage> Images;

	/** The outputs that stayed in GPU memory, keyed like Images; never an output of Images. */
	TMap<FName, TSharedRef<const FTextureSynthesisGPUImage>> GPUImages;

	/** Why there is no image; empty on success. */
	FText Error;

	/** Whether there is at least one image and every image holds pixels. */
	UE_API bool IsValid() const;

	/** Whether every output is in Images. */
	UE_API bool HasCPUImages() const;

	/** The size of InOutput's image, CPU or GPU; zero when the result has none. */
	UE_API FIntPoint GetImageSize(FName InOutput) const;

	/**
	 * This result with every output in Images: the GPU images are read back (once each, shared with other callers of
	 * FTextureSynthesisGPUImage::ReadBackAsync) and kept in GPUImages. Set on the game thread; an error result when a
	 * readback failed. Game thread.
	 */
	UE_API TFuture<FTextureSynthesisResult> ReadBackAsync() const;

	/**
	 * ReadBackAsync's result now: the game thread waits for the readbacks still to do (FTextureSynthesisGPUImage::ReadBackNow).
	 * Game thread.
	 */
	UE_API FTextureSynthesisResult ReadBackNow() const;
};

/**
 * One texture synthesis model as a host drives it, for example for the character an editor edits: the model of a TS
 * config asset (UTextureSynthesisConfig::CreateModel) with its options, the head its textures are made for, and the
 * requests. Created and used on the game thread, which it never blocks while the model loads or a request runs.
 *
 * - StartLoadAsync loads the model on a background task and completes on the game thread. The model comes from the
 *   developer override of the process (-TextureSynthesisModel= or TextureSynthesis.ModelSource), else from the config
 *   asset (GetModelSource). Models of the same source share what they load (the stylized model shares its loaded model
 *   per source); the head and the requests stay per session.
 * - SetHeadMesh and UpdateHeadMesh take the head at once and hand it to the model on a later tick, when no request
 *   runs. A model that needs no head (ITextureSynthesisModel::RequiresHeadMesh) gets none.
 * - StartTextureSynthesisRequestAsync returns at once; the request runs on later ticks. One request runs at a time and
 *   only the newest waiting request starts next: a waiting request that a newer one replaces completes with an error.
 *
 * Every future is set exactly once, on the game thread, also when the session is released or shut down first or a newer
 * load replaces one that is still running.
 */
class FTextureSynthesisSession final : public TSharedFromThis<FTextureSynthesisSession>
{
	/** Restricts construction to Create, which can name it. */
	struct FPrivateToken
	{
		explicit FPrivateToken() = default;
	};

public:
	/** A session without a model; StartLoadAsync names it. InLogName is the name its log lines give it (see SetLogName). */
	UE_API static TSharedRef<FTextureSynthesisSession> Create(const FString& InLogName = FString());

	/** Texture requests started by every session of the process, for logs and tests (e.g. that opening a character runs none). */
	UE_API static int32 GetNumRequestsRun();

	/** Use Create. */
	UE_API FTextureSynthesisSession(FPrivateToken, const FString& InLogName);
	UE_API ~FTextureSynthesisSession();

	UE_NONCOPYABLE(FTextureSynthesisSession)

	/**
	 * Starts loading the model of InConfig with InOptions, a value of its options struct (empty for the defaults). A
	 * model already loaded from the same source with the same config and options is kept. While the new model loads,
	 * the session serves no request: a waiting request completes with an error, and a running one when the new model
	 * arrives. A load still running is replaced; its future gives an error. The future gives an empty text once the
	 * session is ready, else the error.
	 */
	UE_API TFuture<FText> StartLoadAsync(TNotNull<const UTextureSynthesisConfig*> InConfig, FConstStructView InOptions);

	/**
	 * Releases the loaded model, as a load that failed does: the waiting and running requests complete with InReason and
	 * IsReady is false until the next StartLoadAsync. The head stays for the next model.
	 */
	UE_API void ReleaseModel(const FText& InReason);

	/** Whether the latest StartLoadAsync completed and requests can be served. */
	UE_API bool IsReady() const;

	/** Identifies the loaded model's content (ITextureSynthesisModel::ReadContentVersion), so that textures of another model are found stale. Empty until ready. */
	UE_API FString GetModelVersion() const;

	/** Whether the model that serves requests (or, while it loads, the next one) needs a head. True before any load. */
	UE_API bool RequiresHeadMesh() const;

	/** The loaded model, for the queries of its UI through ITextureSynthesisModel::GetExtension; null until ready. */
	UE_API TSharedPtr<const ITextureSynthesisModel> GetModel() const;

	/** The TS config asset of the loaded model; null until ready. */
	UE_API const UTextureSynthesisConfig* GetConfig() const;

	/** The head the textures are made for, a new one or a replacement; InHeadName names it in the log. Applied between requests. */
	UE_API void SetHeadMesh(FHeadMesh&& InHeadMesh, FStringView InHeadName);

	/** A new shape of the head that SetHeadMesh set (a sculpt commit); sets it when the model does not hold it yet. */
	UE_API void UpdateHeadMesh(FHeadMesh&& InHeadMesh, FStringView InHeadName);

	/** Releases the head: requests fail with InReason until another head is set. */
	UE_API void ResetHeadMesh(FStringView InReason);

	/**
	 * Requests the images of InOutputs (entry names of the config's outputs enum) for InInputs, a value of the config's
	 * inputs struct, which is copied. Refused at once (an error result) while not ready or for inputs or outputs the
	 * model does not take.
	 */
	UE_API TFuture<FTextureSynthesisResult> StartTextureSynthesisRequestAsync(FConstStructView InInputs, TConstArrayView<FName> InOutputs,
		ETextureSynthesisOutputMemory InMemory = ETextureSynthesisOutputMemory::CPU);

	/** The name the log lines give the session, for example the asset name of the character; "unnamed" when empty. */
	UE_API void SetLogName(const FString& InLogName);

	/**
	 * Ends the session's work before its host goes away (tool shutdown, engine exit): every pending future completes with
	 * an error, and a request that still runs on another thread is waited for, so that none of its work (render commands,
	 * GPU releases) outlives the host. The session serves nothing afterwards.
	 */
	UE_API void Shutdown();

	/** True while a request runs on its task. */
	bool IsRequestRunning() const
	{
		return RunningRequest.IsValid();
	}

	/** True while a request waits for the running one or for the next tick. */
	bool IsRequestWaiting() const
	{
		return PendingRequest.IsValid();
	}

	/** True while a load runs. */
	bool IsLoading() const
	{
		return LoadPromise.IsSet();
	}

	/** Wall-clock seconds of the last request, from its start to its result. */
	double GetLastRequestSeconds() const
	{
		return LastRequestSeconds;
	}

	/** Game-thread seconds of the last request: the head mesh change it applied, its start and its finish. */
	double GetLastRequestGameThreadSeconds() const
	{
		return LastRequestGameThreadSeconds;
	}

private:
	enum class EHeadMeshChange : uint8
	{
		None,
		Set,
		Update,
	};

	/** IsReady holds in Ready only. */
	enum class EState : uint8
	{
		/** Created, nothing loaded. */
		Idle,
		Loading,
		Ready,
		Failed,
		/** Shutdown ended its work; it serves nothing more. */
		ShutDown,
	};

	static const TCHAR* GetStateName(EState InState);

	/**
	 * Logs the change to InState with InWhy, once per change: a move to Failed as a Warning, unless bInExpectedFailure (a
	 * process that cannot render, such as -nullrhi, where failing is the expected outcome), then at Log like the others.
	 */
	void SetState(EState InState, const FString& InWhy, bool bInExpectedFailure = false);

	const TCHAR* GetLogName() const;

	/** Sets InPromise with an error result and logs it. bInChatty logs it as Verbose (a request that a newer one replaced). */
	void CompleteWithError(TPromise<FTextureSynthesisResult>& InPromise, uint32 InRequestId, const FText& InError, bool bInChatty = false);

	struct FPendingRequest
	{
		/** The session's number of the request, for the log ("P<id>"). */
		uint32 Id = 0;
		FInstancedStruct Inputs;
		TArray<FName> Outputs;
		ETextureSynthesisOutputMemory Memory = ETextureSynthesisOutputMemory::CPU;
		TPromise<FTextureSynthesisResult> Promise;
	};

	/** Made from the promise of a request whose task started, so that it never holds a promise of its own that nobody sets. */
	struct FRunningRequest
	{
		explicit FRunningRequest(TPromise<FTextureSynthesisResult>&& InPromise)
			: Promise(MoveTemp(InPromise))
		{
		}

		uint32 Id = 0;
		TArray<FName> Outputs;
		ETextureSynthesisOutputMemory Memory = ETextureSynthesisOutputMemory::CPU;
		TPromise<FTextureSynthesisResult> Promise;
		TSharedPtr<FTextureRequestTask> Task;
		double StartTime = 0.0;
		double GameThreadSeconds = 0.0;
	};

	/** What the load task hands to the game thread. */
	struct FModelLoadResult
	{
		TSharedPtr<ITextureSynthesisModel> Model;
		FString ModelVersion;
		/** Empty when the model loaded. */
		FString Error;
		double LoadSeconds = 0.0;
	};

	void QueueHeadMesh(FHeadMesh&& InHeadMesh, FStringView InHeadName, EHeadMeshChange InChange);

	void HandleModelLoaded(uint32 InLoadId, FModelLoadResult InResult);

	/** Runs the queued head mesh change and request on the next tick. */
	void ScheduleWork();

	/** Finishes the running request when it is done, then applies the queued head mesh change and starts the newest request. Ticks again while a request runs. */
	bool Tick(float InDeltaTime);

	/** Gives the model the queued head mesh. False, with the reason, when the model refused it or there is none. */
	bool ApplyHeadMesh(FString& OutError);

	/** Starts InRequest on the model; sets its future at once when it cannot start. */
	void StartRequest(TUniquePtr<FPendingRequest> InRequest, double InHeadMeshSeconds);

	/** Takes the result of the running request, which is done, and sets its future. */
	void FinishRequest();

	/** Forgets the config, options and source of the load that ran last. */
	void ResetLoading();

	/** Sets the waiting load and the waiting and running requests with InReason. */
	void FailPending(const FText& InReason);

	TSharedPtr<ITextureSynthesisModel> Model;

	/** See GetModelVersion; empty until a model is loaded. */
	FString ModelVersion;

	/**
	 * The TS config asset of the loaded model, and of the one loading; kept alive with them. The Loading members are reset
	 * once their load ends, fails or is replaced, so that no failed load keeps an asset or its files alive.
	 */
	TStrongObjectPtr<const UTextureSynthesisConfig> LoadedConfig;
	TStrongObjectPtr<const UTextureSynthesisConfig> LoadingConfig;

	/** The model options of the loaded model, and of the one loading. */
	FInstancedStruct LoadedOptions;
	FInstancedStruct LoadingOptions;

	/** The model source of the loaded model, and of the one loading. A re-import of the asset makes a new source. */
	TSharedPtr<const IResourceSource> LoadedModelSource;
	TSharedPtr<const IResourceSource> LoadingModelSource;

	bool bRequiresHeadMesh = true;

	/** Set while a load runs. */
	TOptional<TPromise<FText>> LoadPromise;

	/** Identifies the latest load; a load that finishes after a newer one started is dropped. */
	uint32 LoadId = 0;

	/** The head as the last SetHeadMesh or UpdateHeadMesh gave it, kept to set it again on a reloaded model. */
	FHeadMesh HeadMesh;
	EHeadMeshChange PendingHeadMeshChange = EHeadMeshChange::None;

	/** Whether the model accepted HeadMesh; the reason when it did not. */
	bool bModelHasHeadMesh = false;
	FString HeadMeshError;

	TUniquePtr<FPendingRequest> PendingRequest;
	TUniquePtr<FRunningRequest> RunningRequest;

	FTSTicker::FDelegateHandle TickerHandle;

	FString LogName;

	EState State = EState::Idle;

	/** The id of the last request queued. */
	uint32 LastRequestId = 0;

	double LastRequestSeconds = 0.0;
	double LastRequestGameThreadSeconds = 0.0;
};
}

#undef UE_API
