// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureSynthesisSession.h"

#include "Async/Async.h"
#include "HAL/PlatformTime.h"
#include "IImageWrapperModule.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "RenderingThread.h"
#include "ResourceSource.h"
#include "Tasks/Task.h"
#include "Templates/Invoke.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisGPUImage.h"
#include "TextureSynthesisLog.h"
#include "TextureSynthesisModel.h"
#include "UObject/Class.h"

#include <atomic>

#define LOCTEXT_NAMESPACE "TextureSynthesisSession"

namespace UE::TextureSynthesis::SessionPrivate
{
	std::atomic<int32> NumRequestsRun = 0;

	/** "(SkinColor=(B=...),...)": a value of a struct as its exported text, every field included, for the log. */
	FString DescribeValue(FConstStructView InValue)
	{
		FString Text;
		if (const UScriptStruct* Struct = InValue.GetScriptStruct())
		{
			// The value is its own defaults, so that fields of value zero (FaceTextureIndex=0) are exported too.
			Struct->ExportText(Text, InValue.GetMemory(), /*Defaults*/ InValue.GetMemory(), /*OwnerObject*/ nullptr, PPF_None, /*ExportRootScope*/ nullptr);
		}
		return Text.IsEmpty() ? FString(TEXT("()")) : Text;
	}

	/** "Albedo 2048x1024, ...": the images of a result, for the log. */
	FString DescribeImages(const FTextureSynthesisResult& InResult)
	{
		FString Text;
		for (const TPair<FName, FImage>& Image : InResult.Images)
		{
			Text += FString::Printf(TEXT("%s%s %dx%d"), Text.IsEmpty() ? TEXT("") : TEXT(", "), *Image.Key.ToString(), Image.Value.SizeX, Image.Value.SizeY);
		}
		for (const TPair<FName, TSharedRef<const FTextureSynthesisGPUImage>>& Image : InResult.GPUImages)
		{
			Text += FString::Printf(TEXT("%s%s %dx%d"), Text.IsEmpty() ? TEXT("") : TEXT(", "), *Image.Key.ToString(), Image.Value->GetSize().X, Image.Value->GetSize().Y);
		}
		return Text.IsEmpty() ? FString(TEXT("no image")) : Text;
	}

	FString JoinNames(TConstArrayView<FName> InNames)
	{
		return FString::JoinBy(InNames, TEXT(", "), UE_PROJECTION_MEMBER(FName, ToString));
	}
}

bool UE::TextureSynthesis::FTextureSynthesisResult::IsValid() const
{
	if (Images.IsEmpty() && GPUImages.IsEmpty())
	{
		return false;
	}
	for (const TPair<FName, FImage>& Image : Images)
	{
		if (Image.Value.GetNumPixels() <= 0)
		{
			return false;
		}
	}
	for (const TPair<FName, TSharedRef<const FTextureSynthesisGPUImage>>& Image : GPUImages)
	{
		if (Image.Value->GetSize().X <= 0 || Image.Value->GetSize().Y <= 0 || Images.Contains(Image.Key))
		{
			return false;
		}
	}
	return true;
}

bool UE::TextureSynthesis::FTextureSynthesisResult::HasCPUImages() const
{
	return GPUImages.IsEmpty();
}

FIntPoint UE::TextureSynthesis::FTextureSynthesisResult::GetImageSize(FName InOutput) const
{
	if (const FImage* Image = Images.Find(InOutput))
	{
		return FIntPoint(Image->SizeX, Image->SizeY);
	}
	const TSharedRef<const FTextureSynthesisGPUImage>* GPUImage = GPUImages.Find(InOutput);
	return GPUImage ? (*GPUImage)->GetSize() : FIntPoint::ZeroValue;
}

TFuture<UE::TextureSynthesis::FTextureSynthesisResult> UE::TextureSynthesis::FTextureSynthesisResult::ReadBackAsync() const
{
	check(IsInGameThread());
	if (GPUImages.IsEmpty())
	{
		return MakeFulfilledPromise<FTextureSynthesisResult>(*this).GetFuture();
	}

	struct FState
	{
		FTextureSynthesisResult Result;
		int32 NumPending = 0;
		TPromise<FTextureSynthesisResult> Promise;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	State->Result = *this;
	State->NumPending = GPUImages.Num();
	TFuture<FTextureSynthesisResult> Future = State->Promise.GetFuture();
	for (const TPair<FName, TSharedRef<const FTextureSynthesisGPUImage>>& Image : GPUImages)
	{
		Image.Value->ReadBackAsync([State, Output = Image.Key](const FImage& InImage)
		{
			if (InImage.GetNumPixels() > 0)
			{
				State->Result.Images.Add(Output, InImage);
			}
			else if (State->Result.Error.IsEmpty())
			{
				State->Result.Error = FText::Format(LOCTEXT("ReadBackFailed", "The '{0}' image could not be read back from the GPU"), FText::FromName(Output));
			}
			if (--State->NumPending == 0)
			{
				if (!State->Result.Error.IsEmpty())
				{
					State->Result.Images.Reset();
				}
				else
				{
					// Every output is on the CPU now; the GPU images stay with the result this one was read from.
					State->Result.GPUImages.Reset();
				}
				State->Promise.SetValue(MoveTemp(State->Result));
			}
		});
	}
	return Future;
}

UE::TextureSynthesis::FTextureSynthesisResult UE::TextureSynthesis::FTextureSynthesisResult::ReadBackNow() const
{
	check(IsInGameThread());
	FTextureSynthesisResult Result = *this;
	if (GPUImages.IsEmpty())
	{
		return Result;
	}
	Result.GPUImages.Reset();
	for (const TPair<FName, TSharedRef<const FTextureSynthesisGPUImage>>& Image : GPUImages)
	{
		const FImage& Pixels = Image.Value->ReadBackNow();
		if (Pixels.GetNumPixels() <= 0)
		{
			Result.Images.Reset();
			Result.Error = FText::Format(LOCTEXT("ReadBackFailed", "The '{0}' image could not be read back from the GPU"), FText::FromName(Image.Key));
			return Result;
		}
		Result.Images.Add(Image.Key, Pixels);
	}
	return Result;
}

namespace UE::TextureSynthesis
{
FTextureSynthesisSession::FTextureSynthesisSession(FPrivateToken, const FString& InLogName)
	: LogName(InLogName)
{
}

TSharedRef<FTextureSynthesisSession> FTextureSynthesisSession::Create(const FString& InLogName)
{
	return MakeShared<FTextureSynthesisSession>(FPrivateToken(), InLogName);
}

int32 FTextureSynthesisSession::GetNumRequestsRun()
{
	return SessionPrivate::NumRequestsRun.load();
}

FTextureSynthesisSession::~FTextureSynthesisSession()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	const int32 NumPending = (LoadPromise.IsSet() ? 1 : 0) + (PendingRequest ? 1 : 0) + (RunningRequest ? 1 : 0);
	const FString Waiting = PendingRequest ? FString::Printf(TEXT("P%u"), PendingRequest->Id) : FString(TEXT("none"));
	const FString Running = RunningRequest ? FString::Printf(TEXT("P%u"), RunningRequest->Id) : FString(TEXT("none"));
	UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': session released in state %ls; %d pending future(s) completed with an error "
		"(load %ls, waiting request %ls, running request %ls)", GetLogName(), GetStateName(State), NumPending, LoadPromise.IsSet() ? TEXT("yes") : TEXT("no"),
		*Waiting, *Running);
	FailPending(LOCTEXT("Released", "The texture synthesis session was released"));
}

const TCHAR* FTextureSynthesisSession::GetStateName(EState InState)
{
	switch (InState)
	{
	case EState::Loading:
		return TEXT("Loading");
	case EState::Ready:
		return TEXT("Ready");
	case EState::Failed:
		return TEXT("Failed");
	case EState::ShutDown:
		return TEXT("ShutDown");
	default:
		return TEXT("Idle");
	}
}

void FTextureSynthesisSession::SetState(EState InState, const FString& InWhy, bool bInExpectedFailure)
{
	if (InState == State)
	{
		return;
	}
	if (InState == EState::Failed && !bInExpectedFailure)
	{
		UE_LOGF(LogTextureSynthesis, Warning, "Texture synthesis '%ls': session state %ls -> %ls: %ls", GetLogName(), GetStateName(State), GetStateName(InState), *InWhy);
	}
	else
	{
		UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': session state %ls -> %ls: %ls", GetLogName(), GetStateName(State), GetStateName(InState), *InWhy);
	}
	State = InState;
}

const TCHAR* FTextureSynthesisSession::GetLogName() const
{
	return LogName.IsEmpty() ? TEXT("unnamed") : *LogName;
}

void FTextureSynthesisSession::SetLogName(const FString& InLogName)
{
	LogName = InLogName;
	if (Model.IsValid())
	{
		Model->SetLogName(InLogName);
	}
}

void FTextureSynthesisSession::CompleteWithError(TPromise<FTextureSynthesisResult>& InPromise, uint32 InRequestId, const FText& InError, bool bInChatty)
{
	if (bInChatty)
	{
		UE_LOGF(LogTextureSynthesis, Verbose, "Texture synthesis '%ls': request P%u completed with an error: %ls", GetLogName(), InRequestId, *InError.ToString());
	}
	else
	{
		UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': request P%u completed with an error: %ls", GetLogName(), InRequestId, *InError.ToString());
	}
	FTextureSynthesisResult Result;
	Result.Error = InError;
	InPromise.SetValue(MoveTemp(Result));
}

void FTextureSynthesisSession::Shutdown()
{
	check(IsInGameThread());
	if (State == EState::ShutDown)
	{
		return;
	}

	if (TickerHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	// The running request's task holds what it reads, so it would end on its own; it is waited for so that it ends while
	// the renderer it enqueues work on is still there. Without a rendering thread the game thread runs the render commands
	// of a model that renders, so waiting for one could never end: such a request is left to end on its own (the stylized
	// model runs its requests at once there, so they are done already).
	const TSharedPtr<FTextureRequestTask> RunningTask = RunningRequest ? RunningRequest->Task : nullptr;
	const uint32 RunningId = RunningRequest ? RunningRequest->Id : 0;
	const bool bCanWait = GIsThreadedRendering || !Model.IsValid() || !Model->RequiresRendering();
	++LoadId;
	FailPending(LOCTEXT("ShutDown", "The texture synthesis session was shut down"));
	ReleaseModel(LOCTEXT("ShutDown", "The texture synthesis session was shut down"));
	SetState(EState::ShutDown, TEXT("shut down by its host"));

	if (RunningTask.IsValid() && !RunningTask->IsDone())
	{
		if (bCanWait)
		{
			const double StartTime = FPlatformTime::Seconds();
			RunningTask->Wait();
			UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': shutdown waited %.0f ms for request P%u to end", GetLogName(),
				(FPlatformTime::Seconds() - StartTime) * 1000.0, RunningId);
		}
		else
		{
			UE_LOGF(LogTextureSynthesis, Warning, "Texture synthesis '%ls': request P%u still runs at shutdown and cannot be waited for without a rendering thread; "
				"it ends on its own", GetLogName(), RunningId);
		}
	}
}

TFuture<FText> FTextureSynthesisSession::StartLoadAsync(TNotNull<const UTextureSynthesisConfig*> InConfig, FConstStructView InOptions)
{
	using namespace SessionPrivate;
	check(IsInGameThread());

	if (State == EState::ShutDown)
	{
		return MakeFulfilledPromise<FText>(LOCTEXT("LoadAfterShutdown", "The texture synthesis session was shut down")).GetFuture();
	}

	// A load still running for an earlier config or options is replaced; its result is dropped when it arrives.
	if (LoadPromise.IsSet())
	{
		LoadPromise->SetValue(LOCTEXT("Superseded", "A newer load of the texture synthesis session replaced this one"));
		LoadPromise.Reset();
	}
	const uint32 ThisLoadId = ++LoadId;

	UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': load %u: model %ls, options %ls %ls", GetLogName(), ThisLoadId, *InConfig->GetPathName(),
		InOptions.GetScriptStruct() ? *InOptions.GetScriptStruct()->GetName() : TEXT("default"), *DescribeValue(InOptions));

	// The source is resolved here, since loading the default config asset belongs to the game thread. No fallback: an asset
	// that holds no model fails the session.
	FString Error;
	const TSharedPtr<const IResourceSource> Source = GetModelSource(InConfig, Error);
	const TSharedPtr<ITextureSynthesisModel> NewModel = Source.IsValid() && InConfig->CheckOptions(InOptions, Error) ? InConfig->CreateModel() : nullptr;
	if (Source.IsValid() && Error.IsEmpty() && !NewModel.IsValid())
	{
		Error = FString::Printf(TEXT("the TS config asset %s creates no model"), *InConfig->GetPathName());
	}
	if (!NewModel.IsValid())
	{
		ReleaseModel(FText::FromString(Error));
		SetState(EState::Failed, FString::Printf(TEXT("no model: %s"), *Error));
		return MakeFulfilledPromise<FText>(FText::FromString(Error)).GetFuture();
	}
	if (NewModel->RequiresRendering() && !FApp::CanEverRender())
	{
		const FText CannotRender = LOCTEXT("CannotRender", "Texture synthesis needs a GPU, and this process cannot render");
		ReleaseModel(CannotRender);
		SetState(EState::Failed, CannotRender.ToString(), /*bInExpectedFailure*/ true);
		return MakeFulfilledPromise<FText>(CannotRender).GetFuture();
	}

	// The same model with the same options needs no new load. A re-imported asset gives a new source, so it loads again.
	FInstancedStruct Options(InOptions);
	if (Model.IsValid() && LoadedModelSource == Source && LoadedConfig.Get() == InConfig && LoadedOptions == Options)
	{
		UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': load %u keeps the loaded model %ls", GetLogName(), ThisLoadId, *ModelVersion);
		ResetLoading();
		SetState(EState::Ready, TEXT("the loaded model serves the new load"));
		if (PendingHeadMeshChange != EHeadMeshChange::None)
		{
			ScheduleWork();
		}
		return MakeFulfilledPromise<FText>(FText()).GetFuture();
	}

	// The image reader of the model files is loaded here, since module loads belong to the game thread.
	FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));

	// The earlier model serves no request while the new one loads (IsReady is false until it is ready): a request waiting
	// for it would be made by the wrong model. A running request ends on its own, or when the new model arrives.
	if (TUniquePtr<FPendingRequest> Pending = MoveTemp(PendingRequest))
	{
		CompleteWithError(Pending->Promise, Pending->Id, LOCTEXT("Reloading", "The texture synthesis session loads another model"));
	}

	LoadPromise.Emplace();
	TFuture<FText> Future = LoadPromise->GetFuture();
	LoadingModelSource = Source;
	LoadingConfig.Reset(InConfig);
	LoadingOptions = Options;
	bRequiresHeadMesh = NewModel->RequiresHeadMesh();
	SetState(EState::Loading, FString::Printf(TEXT("load %u loads the model of %ls (%ls) on a task"), ThisLoadId, *InConfig->GetPathName(), *InConfig->GetClass()->GetName()));

	// Load runs CPU work only (for the stylized model it reads ~90 MB and prepares the head layout's GPU data), so it leaves
	// the game thread on a new object that no other thread uses, as ITextureSynthesisModel allows. The version is read from
	// the source. The model goes back to the game thread, where it is used, or destroyed if this session is gone. A load
	// takes seconds, so it runs at background priority and leaves the workers to frame work.
	NewModel->SetLogName(LogName);
	const TWeakPtr<FTextureSynthesisSession> WeakThis = AsWeak();
	UE::Tasks::Launch(UE_SOURCE_LOCATION, [WeakThis, ThisLoadId, LoadingModel = NewModel, Options = MoveTemp(Options), Source = Source.ToSharedRef()]() mutable
	{
		const double StartTime = FPlatformTime::Seconds();
		FModelLoadResult Result;
		if (LoadingModel->Load(Source, FConstStructView(Options), Result.Error))
		{
			Result.LoadSeconds = FPlatformTime::Seconds() - StartTime;
			FString VersionError;
			if (!LoadingModel->ReadContentVersion(Source, Result.ModelVersion, VersionError))
			{
				Result.Error = FString::Printf(TEXT("the model version cannot be read: %s"), *VersionError);
			}
		}
		else if (Result.Error.IsEmpty())
		{
			Result.Error = TEXT("the model did not load and gave no reason");
		}
		Result.Model = MoveTemp(LoadingModel);

		AsyncTask(ENamedThreads::GameThread, [WeakThis, ThisLoadId, Result = MoveTemp(Result)]() mutable
		{
			if (const TSharedPtr<FTextureSynthesisSession> This = WeakThis.Pin())
			{
				This->HandleModelLoaded(ThisLoadId, MoveTemp(Result));
			}
		});
	}, LowLevelTasks::ETaskPriority::BackgroundNormal);

	return Future;
}

void FTextureSynthesisSession::HandleModelLoaded(uint32 InLoadId, FModelLoadResult InResult)
{
	if (InLoadId != LoadId || !LoadPromise.IsSet())
	{
		// A newer load, a release or the shutdown replaced this one and already set its future.
		UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': the model of load %u is dropped: load %u replaced it", GetLogName(), InLoadId, LoadId);
		return;
	}

	if (!InResult.Error.IsEmpty())
	{
		ReleaseModel(FText::Format(LOCTEXT("LoadFailedForRequest", "The texture synthesis model did not load: {0}"), FText::FromString(InResult.Error)));
		SetState(EState::Failed, FString::Printf(TEXT("the model did not load: %s"), *InResult.Error));
		LoadPromise->SetValue(FText::Format(LOCTEXT("LoadFailed", "The texture synthesis model did not load: {0}"), FText::FromString(InResult.Error)));
		LoadPromise.Reset();
		return;
	}

	if (TUniquePtr<FRunningRequest> Running = MoveTemp(RunningRequest))
	{
		// Its result belongs to the model that is replaced; the host requests again for the new one.
		CompleteWithError(Running->Promise, Running->Id, LOCTEXT("ModelReplaced", "The texture synthesis model was loaded again while the request ran"));
	}

	Model = MoveTemp(InResult.Model);
	ModelVersion = MoveTemp(InResult.ModelVersion);
	LoadedModelSource = MoveTemp(LoadingModelSource);
	LoadedConfig = MoveTemp(LoadingConfig);
	LoadedOptions = MoveTemp(LoadingOptions);
	ResetLoading();
	bRequiresHeadMesh = Model->RequiresHeadMesh();
	UE_LOGF(LogTextureSynthesis, Display, "Texture synthesis '%ls': model %ls of %ls (%ls) loaded in %.2f s from %ls; %ls", GetLogName(), *ModelVersion,
		*LoadedConfig->GetPathName(), *LoadedConfig->GetClass()->GetName(), InResult.LoadSeconds, LoadedModelSource ? *LoadedModelSource->GetDescription() : TEXT("no source"),
		bRequiresHeadMesh ? TEXT("it makes textures for a head") : TEXT("it needs no head"));
	SetState(EState::Ready, FString::Printf(TEXT("model %s loaded for load %u"), *ModelVersion, InLoadId));
	bModelHasHeadMesh = false;
	if (!bRequiresHeadMesh)
	{
		HeadMesh.Reset();
		PendingHeadMeshChange = EHeadMeshChange::None;
	}
	else if (!HeadMesh.Positions.IsEmpty())
	{
		// A new model has no head yet; the last one given is set on the next tick, before any request runs.
		PendingHeadMeshChange = EHeadMeshChange::Set;
		ScheduleWork();
	}

	LoadPromise->SetValue(FText());
	LoadPromise.Reset();
}

bool FTextureSynthesisSession::IsReady() const
{
	// The state decides: a session that loads another model, or failed to, keeps no claim on the model it held before.
	return State == EState::Ready && Model.IsValid() && Model->IsValid();
}

FString FTextureSynthesisSession::GetModelVersion() const
{
	return IsReady() ? ModelVersion : FString();
}

bool FTextureSynthesisSession::RequiresHeadMesh() const
{
	return bRequiresHeadMesh;
}

TSharedPtr<const ITextureSynthesisModel> FTextureSynthesisSession::GetModel() const
{
	return IsReady() ? Model : nullptr;
}

const UTextureSynthesisConfig* FTextureSynthesisSession::GetConfig() const
{
	return IsReady() ? LoadedConfig.Get() : nullptr;
}

void FTextureSynthesisSession::SetHeadMesh(FHeadMesh&& InHeadMesh, FStringView InHeadName)
{
	QueueHeadMesh(MoveTemp(InHeadMesh), InHeadName, EHeadMeshChange::Set);
}

void FTextureSynthesisSession::UpdateHeadMesh(FHeadMesh&& InHeadMesh, FStringView InHeadName)
{
	QueueHeadMesh(MoveTemp(InHeadMesh), InHeadName, EHeadMeshChange::Update);
}

void FTextureSynthesisSession::ResetHeadMesh(FStringView InReason)
{
	check(IsInGameThread());
	// The model keeps the GPU maps of the old head until it is released or gets another head; requests fail meanwhile.
	UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': head mesh released: %.*ls", GetLogName(), InReason.Len(), InReason.GetData());
	HeadMesh.Reset();
	PendingHeadMeshChange = EHeadMeshChange::None;
	bModelHasHeadMesh = false;
	HeadMeshError = FString(InReason);
}

void FTextureSynthesisSession::QueueHeadMesh(FHeadMesh&& InHeadMesh, FStringView InHeadName, EHeadMeshChange InChange)
{
	check(IsInGameThread());

	if (!bRequiresHeadMesh)
	{
		UE_LOGF(LogTextureSynthesis, Verbose, "Texture synthesis '%ls': head of '%.*ls' not kept: the model needs no head", GetLogName(), InHeadName.Len(), InHeadName.GetData());
		return;
	}

	HeadMesh = MoveTemp(InHeadMesh);
	// An update of a head the model does not hold yet sets it.
	PendingHeadMeshChange = (InChange == EHeadMeshChange::Update && bModelHasHeadMesh && PendingHeadMeshChange != EHeadMeshChange::Set)
		? EHeadMeshChange::Update
		: EHeadMeshChange::Set;
	UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': head %ls of '%.*ls' queued: %d vertices, applied %ls", GetLogName(),
		PendingHeadMeshChange == EHeadMeshChange::Set ? TEXT("set") : TEXT("update"), InHeadName.Len(), InHeadName.GetData(), HeadMesh.Positions.Num(),
		IsReady() ? TEXT("on the next tick") : TEXT("once the model is ready"));
	if (IsReady())
	{
		ScheduleWork();
	}
}

TFuture<FTextureSynthesisResult> FTextureSynthesisSession::StartTextureSynthesisRequestAsync(FConstStructView InInputs, TConstArrayView<FName> InOutputs,
	ETextureSynthesisOutputMemory InMemory)
{
	using namespace SessionPrivate;
	check(IsInGameThread());

	auto MakeError = [this](const FText& InError)
	{
		UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': request refused: %ls", GetLogName(), *InError.ToString());
		FTextureSynthesisResult Result;
		Result.Error = InError;
		return MakeFulfilledPromise<FTextureSynthesisResult>(MoveTemp(Result)).GetFuture();
	};

	if (!IsReady())
	{
		return MakeError(LOCTEXT("NotReady", "The texture synthesis model is not loaded"));
	}

	const UScriptStruct* InputsStruct = LoadedConfig->GetInputsStruct();
	if (!InInputs.IsValid() || InInputs.GetScriptStruct() != InputsStruct)
	{
		return MakeError(FText::Format(LOCTEXT("WrongInputs", "The texture synthesis session needs {0}"), FText::FromString(InputsStruct ? InputsStruct->GetStructCPPName() : FString())));
	}

	const TArray<FName> OutputNames = LoadedConfig->GetOutputNames();
	if (InOutputs.IsEmpty())
	{
		return MakeError(FText::Format(LOCTEXT("NoOutput", "A texture request names no output; texture synthesis makes {0}"), FText::FromString(JoinNames(OutputNames))));
	}
	for (const FName Output : InOutputs)
	{
		if (!OutputNames.Contains(Output))
		{
			return MakeError(FText::Format(LOCTEXT("WrongOutput", "Texture synthesis makes the {0} output{1} only, not '{2}'"), FText::FromString(JoinNames(OutputNames)),
				FText::FromString(OutputNames.Num() == 1 ? TEXT("") : TEXT("s")), FText::FromName(Output)));
		}
	}

	const uint32 RequestId = ++LastRequestId;
	if (PendingRequest)
	{
		// Every edit of a drag replaces the waiting request, so this is chatty.
		CompleteWithError(PendingRequest->Promise, PendingRequest->Id,
			FText::Format(LOCTEXT("RequestSupersededBy", "A newer texture request (P{0}) replaced this one before it ran"), FText::AsNumber(RequestId)), /*bInChatty*/ true);
	}

	const FString RunningText = RunningRequest ? FString::Printf(TEXT("; P%u is running"), RunningRequest->Id) : FString();
	UE_LOGF(LogTextureSynthesis, Verbose, "Texture synthesis '%ls': request P%u queued (%ls, inputs %ls)%ls", GetLogName(), RequestId, *JoinNames(InOutputs),
		*DescribeValue(InInputs), *RunningText);
	PendingRequest = MakeUnique<FPendingRequest>();
	PendingRequest->Id = RequestId;
	PendingRequest->Inputs = FInstancedStruct(InInputs);
	PendingRequest->Outputs = TArray<FName>(InOutputs);
	PendingRequest->Memory = InMemory;
	TFuture<FTextureSynthesisResult> Future = PendingRequest->Promise.GetFuture();
	ScheduleWork();
	return Future;
}

void FTextureSynthesisSession::ScheduleWork()
{
	if (!TickerHandle.IsValid())
	{
		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FTextureSynthesisSession::Tick));
	}
}

bool FTextureSynthesisSession::Tick(float InDeltaTime)
{
	if (RunningRequest)
	{
		if (!RunningRequest->Task->IsDone())
		{
			return true;
		}
		FinishRequest();
	}

	if (!IsReady())
	{
		TickerHandle.Reset();
		return false;
	}

	// The head mesh changes only between requests, so a running request and the model agree about the head.
	const double HeadMeshStartTime = FPlatformTime::Seconds();
	FString HeadError;
	const bool bHasHead = !bRequiresHeadMesh || ApplyHeadMesh(HeadError);
	const double HeadMeshSeconds = FPlatformTime::Seconds() - HeadMeshStartTime;

	if (TUniquePtr<FPendingRequest> Request = MoveTemp(PendingRequest))
	{
		if (bHasHead)
		{
			StartRequest(MoveTemp(Request), HeadMeshSeconds);
		}
		else
		{
			CompleteWithError(Request->Promise, Request->Id,
				FText::Format(LOCTEXT("NoHead", "Texture synthesis has no head to make a texture for: {0}"), FText::FromString(HeadError)));
		}
	}

	if (RunningRequest)
	{
		// Polls the running request on the next ticks.
		return true;
	}

	// One-shot: the next change schedules the next tick.
	TickerHandle.Reset();
	return false;
}

bool FTextureSynthesisSession::ApplyHeadMesh(FString& OutError)
{
	const EHeadMeshChange Change = PendingHeadMeshChange;
	PendingHeadMeshChange = EHeadMeshChange::None;
	if (Change != EHeadMeshChange::None)
	{
		FString Error;
		const double StartTime = FPlatformTime::Seconds();
		const bool bApplied = Change == EHeadMeshChange::Update
			? Model->UpdateHeadMesh(HeadMesh.GetView(), Error)
			: Model->SetHeadMesh(HeadMesh.GetView(), Error);
		bModelHasHeadMesh = bApplied;
		HeadMeshError = bApplied ? FString() : Error;
		if (!bApplied)
		{
			UE_LOGF(LogTextureSynthesis, Warning, "Texture synthesis '%ls': the model refused the head mesh (options %ls): %ls", GetLogName(),
				*SessionPrivate::DescribeValue(FConstStructView(LoadedOptions)), *Error);
		}
		else
		{
			UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': queued head %ls applied in %.2f ms: %d vertices, %d triangles", GetLogName(),
				Change == EHeadMeshChange::Set ? TEXT("set") : TEXT("update"), (FPlatformTime::Seconds() - StartTime) * 1000.0, HeadMesh.Positions.Num(), HeadMesh.NumTriangles());
		}
	}
	else if (!bModelHasHeadMesh && HeadMeshError.IsEmpty())
	{
		HeadMeshError = TEXT("no head mesh is set");
	}

	OutError = HeadMeshError;
	return bModelHasHeadMesh;
}

void FTextureSynthesisSession::StartRequest(TUniquePtr<FPendingRequest> InRequest, double InHeadMeshSeconds)
{
	using namespace SessionPrivate;

	const double StartTime = FPlatformTime::Seconds();
	++NumRequestsRun;

	// The running request is made only once the task exists: a request that does not start keeps its promise in InRequest,
	// which is set here, and no promise is destroyed unset.
	FString Error;
	const bool bGPUResident = InRequest->Memory == ETextureSynthesisOutputMemory::GPUWhenAvailable;
	TSharedPtr<FTextureRequestTask> Task = bGPUResident ? Model->StartGPUResidentRequestAsync(FConstStructView(InRequest->Inputs), InRequest->Outputs, Error)
		: Model->StartTextureSynthesisRequestAsync(FConstStructView(InRequest->Inputs), InRequest->Outputs, Error);
	if (!Task.IsValid())
	{
		UE_LOGF(LogTextureSynthesis, Warning, "Texture synthesis '%ls': request P%u failed to start: %ls", GetLogName(), InRequest->Id, *Error);
		CompleteWithError(InRequest->Promise, InRequest->Id, FText::Format(LOCTEXT("RequestFailed", "Texture synthesis failed: {0}"), FText::FromString(Error)));
		return;
	}

	TUniquePtr<FRunningRequest> Running = MakeUnique<FRunningRequest>(MoveTemp(InRequest->Promise));
	Running->Task = MoveTemp(Task);
	Running->Id = InRequest->Id;
	// Every move of a drag starts one, so the exported inputs are Verbose only.
	UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': request P%u started as TS request #%u: %ls", GetLogName(), Running->Id, Running->Task->GetRequestId(),
		*JoinNames(InRequest->Outputs));
	UE_LOGF(LogTextureSynthesis, Verbose, "Texture synthesis '%ls': request P%u inputs %ls", GetLogName(), Running->Id, *DescribeValue(FConstStructView(InRequest->Inputs)));
	Running->Outputs = MoveTemp(InRequest->Outputs);
	Running->Memory = InRequest->Memory;
	Running->StartTime = StartTime;
	Running->GameThreadSeconds = InHeadMeshSeconds + (FPlatformTime::Seconds() - StartTime);
	RunningRequest = MoveTemp(Running);
}

void FTextureSynthesisSession::FinishRequest()
{
	using namespace SessionPrivate;

	const double FinishStartTime = FPlatformTime::Seconds();
	const TUniquePtr<FRunningRequest> Running = MoveTemp(RunningRequest);

	FTextureSynthesisResult Result;
	FString Error;
	const bool bFinished = Running->Memory == ETextureSynthesisOutputMemory::GPUWhenAvailable
		? Model->FinishGPUResidentRequest(*Running->Task, Result.Images, Result.GPUImages, Error)
		: Model->FinishRequest(*Running->Task, Result.Images, Error);
	if (!bFinished)
	{
		UE_LOGF(LogTextureSynthesis, Warning, "Texture synthesis '%ls': request P%u failed: %ls", GetLogName(), Running->Id, *Error);
		CompleteWithError(Running->Promise, Running->Id, FText::Format(LOCTEXT("RequestFailed", "Texture synthesis failed: {0}"), FText::FromString(Error)));
		return;
	}
	for (const FName Output : Running->Outputs)
	{
		if (!Result.Images.Contains(Output) && !Result.GPUImages.Contains(Output))
		{
			const FText Missing = FText::Format(LOCTEXT("MissingOutput", "Texture synthesis failed: the model made no '{0}' image"), FText::FromName(Output));
			UE_LOGF(LogTextureSynthesis, Warning, "Texture synthesis '%ls': request P%u failed: %ls", GetLogName(), Running->Id, *Missing.ToString());
			CompleteWithError(Running->Promise, Running->Id, Missing);
			return;
		}
	}

	const double Now = FPlatformTime::Seconds();
	LastRequestSeconds = Now - Running->StartTime;
	LastRequestGameThreadSeconds = Running->GameThreadSeconds + (Now - FinishStartTime);
	UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': request P%u completed: %ls in %.0f ms, %.2f ms on the game thread%ls", GetLogName(), Running->Id,
		*DescribeImages(Result), LastRequestSeconds * 1000.0, LastRequestGameThreadSeconds * 1000.0, Result.GPUImages.IsEmpty() ? TEXT("") : TEXT(", kept on the GPU"));
	Running->Promise.SetValue(MoveTemp(Result));
}

void FTextureSynthesisSession::ReleaseModel(const FText& InReason)
{
	check(IsInGameThread());

	if (PendingRequest)
	{
		CompleteWithError(PendingRequest->Promise, PendingRequest->Id, InReason);
		PendingRequest.Reset();
	}

	if (RunningRequest)
	{
		// The task holds what it reads and ends on its own.
		CompleteWithError(RunningRequest->Promise, RunningRequest->Id, InReason);
		RunningRequest.Reset();
	}

	if (Model.IsValid())
	{
		UE_LOGF(LogTextureSynthesis, Log, "Texture synthesis '%ls': model %ls released: %ls", GetLogName(), *ModelVersion, *InReason.ToString());
	}
	Model.Reset();
	ModelVersion.Reset();
	LoadedModelSource.Reset();
	LoadedConfig.Reset();
	LoadedOptions.Reset();
	ResetLoading();
	bModelHasHeadMesh = false;
	if (!HeadMesh.Positions.IsEmpty())
	{
		// The next model gets the head that was last given.
		PendingHeadMeshChange = EHeadMeshChange::Set;
	}
}

void FTextureSynthesisSession::ResetLoading()
{
	LoadingModelSource.Reset();
	LoadingConfig.Reset();
	LoadingOptions.Reset();
}

void FTextureSynthesisSession::FailPending(const FText& InReason)
{
	if (LoadPromise.IsSet())
	{
		LoadPromise->SetValue(InReason);
		LoadPromise.Reset();
	}

	if (PendingRequest)
	{
		CompleteWithError(PendingRequest->Promise, PendingRequest->Id, InReason);
		PendingRequest.Reset();
	}

	if (RunningRequest)
	{
		// The task holds what it reads and ends on its own.
		CompleteWithError(RunningRequest->Promise, RunningRequest->Id, InReason);
		RunningRequest.Reset();
	}
}
}

#undef LOCTEXT_NAMESPACE
