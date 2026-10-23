// Copyright Epic Games, Inc. All Rights Reserved.

#include "ShaderCompiler/ShaderCompilerDerivedDataBuild.h"

#if WITH_EDITOR

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Compression/CompressedBuffer.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "DerivedDataBuild.h"
#include "DerivedDataBuildAction.h"
#include "DerivedDataBuildFunctionRegistry.h"
#include "DerivedDataBuildInputs.h"
#include "DerivedDataBuildOutput.h"
#include "DerivedDataBuildSession.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "DerivedDataValueId.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Logging/StructuredLog.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/StringBuilder.h"
#include "ShaderBuildSchema.h"
#include "ShaderCompiler/ShaderCompilerInternal.h"
#include "ShaderCompilerJobTypes.h"
#include "ShaderParameterMetadata.h"

namespace UE
{

struct FShaderCompileDerivedDataBuildThreadRunnable::FState
{
	struct FFinishedJob
	{
		FShaderCommonCompileJobPtr Job;
		bool bBuilt = false;
	};

	mutable FMutex Mutex;
	TSet<FShaderCommonCompileJobPtr> InFlightJobs;
	TArray<FFinishedJob> FinishedJobs;
	TSet<FString> LoggedReasons;

	int32 NumInFlight = 0;
	int64 NumBuilt = 0;
	int64 NumCompiledLocally = 0;
	int64 NumReported = 0;

	/** Logs the first occurrence of each reason for compiling in-process. Returns true if logged. */
	bool LogLocalCompileReason(const FString& Reason)
	{
		bool bAlreadyLogged = false;
		{
			TUniqueLock Lock(Mutex);
			LoggedReasons.Add(Reason, &bAlreadyLogged);
		}
		UE_CLOGF(!bAlreadyLogged, LogShaderCompilers, Warning,
			"Compiling shaders in-process instead of with a derived data build: %ls", *Reason);
		return !bAlreadyLogged;
	}

	// The owner is last to cancel its builds before destroying the session or the state used by their callbacks.
	DerivedData::FOptionalBuildSession Session;
	DerivedData::FRequestOwner Owner{DerivedData::EPriority::Normal};
};

} // UE

namespace UE::ShaderCompiler::Private
{

static FCompressedBuffer MakeBuildInput(const FSharedBuffer& Buffer)
{
	return FCompressedBuffer::Compress(Buffer, ECompressedBufferCompressor::NotSet, ECompressedBufferCompressionLevel::None);
}

/** Adds the inputs of one job or pipeline stage. StageIndex is INDEX_NONE for a single job. */
static bool AddJobInputs(
	const FShaderCompileJob& Job,
	int32 StageIndex,
	DerivedData::FBuildActionBuilder& ActionBuilder,
	DerivedData::FBuildInputsBuilder& InputsBuilder,
	FString& OutReason)
{
	using namespace ShaderBuild;

	auto AddInput = [StageIndex, &ActionBuilder, &InputsBuilder](FAnsiStringView Key, const FCompressedBuffer& Buffer)
	{
		if (StageIndex == INDEX_NONE)
		{
			ActionBuilder.AddInput(Key, Buffer.GetRawHash(), Buffer.GetRawSize());
			InputsBuilder.AddInput(Key, Buffer);
		}
		else
		{
			const auto StageKey = MakeStageKey(Key, StageIndex);
			ActionBuilder.AddInput(StageKey, Buffer.GetRawHash(), Buffer.GetRawSize());
			InputsBuilder.AddInput(StageKey, Buffer);
		}
	};

	// The source is referenced, not copied; the job outlives its build because the completion holds a reference.
	const FMemoryView Source = Job.PreprocessOutput.GetCompressedSource();
	if (Source.IsEmpty())
	{
		OutReason = "A job has no compressed source.";
		return false;
	}
	AddInput(SourceKey, MakeBuildInput(FSharedBuffer::MakeView(Source)));

	if (Job.SecondaryPreprocessOutput)
	{
		const FMemoryView SecondarySource = Job.SecondaryPreprocessOutput->GetCompressedSource();
		if (SecondarySource.IsEmpty())
		{
			OutReason = "A job has no compressed secondary source.";
			return false;
		}
		AddInput(SecondarySourceKey, MakeBuildInput(FSharedBuffer::MakeView(SecondarySource)));
	}

	if (Job.Input.SharedEnvironment)
	{
		AddInput(SharedEnvironmentKey, MakeBuildInput(Job.Input.SharedEnvironment->GetSerializedCompilationDependencies()));
	}

	if (Job.Input.RootParametersStructure)
	{
		AddInput(ParameterStructuresKey, MakeBuildInput(WriteParameterStructures(*Job.Input.RootParametersStructure)));
	}

	return true;
}

static bool CanBuildJob(const FShaderCompileJob& Job, FString& OutReason)
{
	// Debug output is written by the compile step to local folders that a remote build cannot reach.
	if (Job.Input.NeedsOriginalShaderSource())
	{
		OutReason = "A job requests debug info or extracted shader source.";
		return false;
	}
	return true;
}

static FSharedString MakeBuildName(const FShaderCommonCompileJob& Job)
{
	TStringBuilder<256> Name;
	if (const FShaderCompileJob* SingleJob = Job.GetSingleShaderJob())
	{
		Name << SingleJob->Input.DebugGroupName << TEXT('/') << SingleJob->Input.EntryPointName
			<< TEXT(" (") << SingleJob->Input.ShaderFormat << TEXT(')');
	}
	else if (const FShaderPipelineCompileJob* PipelineJob = Job.GetShaderPipelineJob())
	{
		Name << PipelineJob->Key.ShaderPipeline->GetName()
			<< TEXT(" (") << PipelineJob->StageJobs[0]->Input.ShaderFormat << TEXT(')');
	}
	return FSharedString(Name);
}

/** Makes the name of the build function for the format and kind, or returns false with the reason that it is unavailable. */
static bool TryMakeFunctionName(FName Format, ShaderBuild::EShaderBuildFunction Kind, FUtf8SharedString& OutFunctionName, FString& OutReason)
{
	OutFunctionName = ShaderBuild::MakeShaderBuildFunctionName(Format, Kind);
	if (!DerivedData::GetBuild().GetFunctionRegistry().FindFunctionVersion(OutFunctionName).IsValid())
	{
		OutReason = FString(WriteToUtf8String<128>("Build function ", OutFunctionName, " is not registered or has more than one version registered."));
		return false;
	}
	return true;
}

static bool TryCreateBuild(
	FShaderCompileJob& Job,
	DerivedData::FOptionalBuildAction& OutAction,
	DerivedData::FOptionalBuildInputs& OutInputs,
	FString& OutReason)
{
	using namespace DerivedData;
	using namespace ShaderBuild;

	const FName Format = Job.Input.ShaderFormat;
	FUtf8SharedString FunctionName;
	if (!TryMakeFunctionName(Format, EShaderBuildFunction::Shader, FunctionName, OutReason) || !CanBuildJob(Job, OutReason))
	{
		return false;
	}

	const uint32 FormatVersion = GetTargetPlatformManagerRef().ShaderFormatVersion(Format);

	IBuild& Build = GetBuild();
	const FSharedString Name = MakeBuildName(Job);
	FBuildActionBuilder ActionBuilder = Build.CreateAction(Name, FunctionName);
	FBuildInputsBuilder InputsBuilder = Build.CreateInputs(Name);

	ActionBuilder.AddConstant(ConstantsKey, WriteConstants(Job, FormatVersion));
	if (!AddJobInputs(Job, INDEX_NONE, ActionBuilder, InputsBuilder, OutReason))
	{
		return false;
	}

	OutAction = ActionBuilder.Build();
	OutInputs = InputsBuilder.Build();
	return true;
}

static bool TryCreateBuild(
	FShaderPipelineCompileJob& Job,
	DerivedData::FOptionalBuildAction& OutAction,
	DerivedData::FOptionalBuildInputs& OutInputs,
	FString& OutReason)
{
	using namespace DerivedData;
	using namespace ShaderBuild;

	if (Job.StageJobs.IsEmpty())
	{
		OutReason = "A pipeline job has no stages.";
		return false;
	}

	const FName Format = Job.StageJobs[0]->Input.ShaderFormat;
	FUtf8SharedString FunctionName;
	if (!TryMakeFunctionName(Format, EShaderBuildFunction::Pipeline, FunctionName, OutReason))
	{
		return false;
	}
	for (const TRefCountPtr<FShaderCompileJob>& StageJob : Job.StageJobs)
	{
		if (!CanBuildJob(*StageJob, OutReason))
		{
			return false;
		}
	}

	const uint32 FormatVersion = GetTargetPlatformManagerRef().ShaderFormatVersion(Format);

	IBuild& Build = GetBuild();
	const FSharedString Name = MakeBuildName(Job);
	FBuildActionBuilder ActionBuilder = Build.CreateAction(Name, FunctionName);
	FBuildInputsBuilder InputsBuilder = Build.CreateInputs(Name);

	ActionBuilder.AddConstant(ConstantsKey, WritePipelineConstants(Job, FormatVersion));
	for (int32 StageIndex = 0; StageIndex < Job.StageJobs.Num(); ++StageIndex)
	{
		if (!AddJobInputs(*Job.StageJobs[StageIndex], StageIndex, ActionBuilder, InputsBuilder, OutReason))
		{
			return false;
		}
	}

	OutAction = ActionBuilder.Build();
	OutInputs = InputsBuilder.Build();
	return true;
}

/** Creates the action and inputs to build a job, or returns false with the reason that it must be compiled in-process. */
static bool TryCreateBuild(
	FShaderCommonCompileJob& Job,
	DerivedData::FOptionalBuildAction& OutAction,
	DerivedData::FOptionalBuildInputs& OutInputs,
	FString& OutReason)
{
	if (FShaderCompileJob* SingleJob = Job.GetSingleShaderJob())
	{
		return TryCreateBuild(*SingleJob, OutAction, OutInputs, OutReason);
	}
	if (FShaderPipelineCompileJob* PipelineJob = Job.GetShaderPipelineJob())
	{
		return TryCreateBuild(*PipelineJob, OutAction, OutInputs, OutReason);
	}
	UE_LOGFMT(LogShaderCompilers, Fatal, "Unknown shader compile job type {Type}.", uint8(Job.Type));
}

static bool ReadJobOutput(const DerivedData::FBuildOutput& Output, FShaderCompileJob& Job, int32 StageIndex, FString& OutError)
{
	using namespace DerivedData;
	using namespace ShaderBuild;

	const FValueId OutputId = StageIndex == INDEX_NONE ? FValueId::FromName(OutputKey) : FValueId::FromName(MakeStageKey(OutputKey, StageIndex));
	const FValueWithId& Value = Output.GetValue(OutputId);
	const FSharedBuffer Data = Value ? Value.GetData().Decompress() : FSharedBuffer();
	if (Data.IsNull())
	{
		OutError = "The build has no output.";
		return false;
	}
	return ReadOutput(Data, Job, OutError);
}

/** Reads the build output into the job. On failure, the job's output is reset and the error is returned. */
static bool ReadBuildOutput(const DerivedData::FBuildOutput& Output, FShaderCommonCompileJob& Job, FString& OutError)
{
	bool bOk = true;
	if (FShaderCompileJob* SingleJob = Job.GetSingleShaderJob())
	{
		bOk = ReadJobOutput(Output, *SingleJob, INDEX_NONE, OutError);
	}
	else if (FShaderPipelineCompileJob* PipelineJob = Job.GetShaderPipelineJob())
	{
		bool bSucceeded = true;
		for (int32 StageIndex = 0; bOk && StageIndex < PipelineJob->StageJobs.Num(); ++StageIndex)
		{
			FShaderCompileJob& StageJob = *PipelineJob->StageJobs[StageIndex];
			bOk = ReadJobOutput(Output, StageJob, StageIndex, OutError);
			bSucceeded &= StageJob.bSucceeded;
		}
		PipelineJob->bSucceeded = bOk && bSucceeded;
	}

	if (!bOk)
	{
		Job.ForEachSingleShaderJob([](FShaderCompileJob& SingleJob)
		{
			SingleJob.Output = FShaderCompilerOutput();
			SingleJob.bSucceeded = false;
		});
	}
	return bOk;
}

} // UE::ShaderCompiler::Private

namespace UE
{

FShaderCompileDerivedDataBuildThreadRunnable::FShaderCompileDerivedDataBuildThreadRunnable(FShaderCompilingManager* InManager)
	: FShaderCompileThreadRunnableBase(InManager)
	, State(MakePimpl<FState>())
{
	State->Session = DerivedData::GetBuild().CreateSession(TEXTVIEW("ShaderCompiler"));
}

bool FShaderCompileDerivedDataBuildThreadRunnable::IsEnabled()
{
	const TCHAR* CommandLine = FCommandLine::Get();
	return FParse::Param(CommandLine, TEXT("DDBShaderCompile")) &&
		!FParse::Param(CommandLine, TEXT("NoDDBShaderCompile")) &&
		!FParse::Param(CommandLine, TEXT("NoShaderWorker")) &&
		FPlatformProcess::SupportsMultithreading();
}

int32 FShaderCompileDerivedDataBuildThreadRunnable::CompilingLoop()
{
	using namespace DerivedData;
	using namespace ShaderCompiler::Private;

	TArray<FShaderCommonCompileJobPtr> PendingJobs;
	{
		FScopeLock Lock(&Manager->CompileQueueSection);
		const TInterval<int32> PriorityRange = GetPriorityRange();
		for (int32 PriorityIndex = PriorityRange.Max; PriorityIndex >= PriorityRange.Min; --PriorityIndex)
		{
			Manager->AllJobs.GetPendingJobs(EShaderCompilerWorkerType::Distributed, EShaderCompileJobPriority(PriorityIndex), 1, INT32_MAX, PendingJobs);
		}
	}

	TArray<FShaderCommonCompileJobPtr> LocalJobs;
	for (const FShaderCommonCompileJobPtr& Job : PendingJobs)
	{
		FOptionalBuildAction Action;
		FOptionalBuildInputs Inputs;
		FString Reason;
		if (!TryCreateBuild(*Job, Action, Inputs, Reason))
		{
			State->LogLocalCompileReason(Reason);
			LocalJobs.Add(Job);
			continue;
		}

		{
			TUniqueLock Lock(State->Mutex);
			State->InFlightJobs.Add(Job);
		}
		++State->NumInFlight;

		FState* LocalState = State.Get();
		State->Session.Get().Build(Action.Get(), Inputs, EBuildPolicy::BuildRemote, State->Owner,
			[LocalState, Job](FBuildCompleteParams&& Params)
			{
				bool bBuilt = false;
				if (Params.Status == EStatus::Ok)
				{
					FString Error;
					bBuilt = ReadBuildOutput(Params.Output, *Job, Error);
					if (!bBuilt)
					{
						LocalState->LogLocalCompileReason(FString(WriteToString<256>("Failed to read the output of ", Params.Output.GetFunction(), ": ", Error)));
					}
				}
				else if (Params.Status == EStatus::Error)
				{
					TStringBuilder<256> Reason;
					Reason << "The build failed for " << Params.Output.GetFunction();
					for (const FBuildOutputMessage& Message : Params.Output.GetMessages())
					{
						Reason << ": " << Message.Message;
					}
					LocalState->LogLocalCompileReason(FString(Reason));
				}

				TUniqueLock Lock(LocalState->Mutex);
				LocalState->FinishedJobs.Add({Job, bBuilt});
			});
	}

	TArray<FState::FFinishedJob> FinishedJobs;
	{
		TUniqueLock Lock(State->Mutex);
		FinishedJobs = MoveTemp(State->FinishedJobs);
		for (const FState::FFinishedJob& FinishedJob : FinishedJobs)
		{
			State->InFlightJobs.Remove(FinishedJob.Job);
		}
	}
	State->NumInFlight -= FinishedJobs.Num();

	for (const FState::FFinishedJob& FinishedJob : FinishedJobs)
	{
		if (!FinishedJob.bBuilt)
		{
			LocalJobs.Add(FinishedJob.Job);
		}
	}

	for (const FShaderCommonCompileJobPtr& Job : LocalJobs)
	{
		Job->ForEachSingleShaderJob([](FShaderCompileJob& SingleJob)
		{
			SingleJob.Output = FShaderCompilerOutput();
			SingleJob.UpdateStatus(EShaderCompileJobStatus::Pending, EShaderCompileJobCompletionMethod::LocalExecution);
		});
		FShaderCompileUtilities::ExecuteShaderCompileJob(*Job);
	}

	if (!FinishedJobs.IsEmpty() || !LocalJobs.IsEmpty())
	{
		FScopeLock Lock(&Manager->CompileQueueSection);
		for (const FState::FFinishedJob& FinishedJob : FinishedJobs)
		{
			if (FinishedJob.bBuilt)
			{
				++State->NumBuilt;
				Manager->ProcessFinishedJob(FinishedJob.Job, EShaderCompileJobStatus::Completed);
			}
		}
		for (const FShaderCommonCompileJobPtr& Job : LocalJobs)
		{
			++State->NumCompiledLocally;
			Manager->ProcessFinishedJob(Job, EShaderCompileJobStatus::Completed);
		}
	}

	const int64 NumCompleted = State->NumBuilt + State->NumCompiledLocally;
	if (NumCompleted > State->NumReported && (NumCompleted - State->NumReported >= 1000 || State->NumInFlight == 0))
	{
		State->NumReported = NumCompleted;
		UE_LOGF(LogShaderCompilers, Display, "Derived data build shader jobs: %" INT64_FMT " built by a worker, %" INT64_FMT " compiled in-process, %d in flight",
			State->NumBuilt, State->NumCompiledLocally, State->NumInFlight);
	}

	if (PendingJobs.IsEmpty() && FinishedJobs.IsEmpty())
	{
		FPlatformProcess::Sleep(0.01f);
	}

	return Manager->AllJobs.GetNumOutstandingJobs() > 0;
}

void FShaderCompileDerivedDataBuildThreadRunnable::ForEachPendingJob(const FShaderCompileJobCallback& PendingJobCallback) const
{
	TUniqueLock Lock(State->Mutex);
	for (const FShaderCommonCompileJobPtr& Job : State->InFlightJobs)
	{
		if (!PendingJobCallback(Job.GetReference()))
		{
			return;
		}
	}
}

const TCHAR* FShaderCompileDerivedDataBuildThreadRunnable::GetThreadName() const
{
	return TEXT("ShaderCompilingThread-DerivedDataBuild");
}

} // UE

#endif // WITH_EDITOR
