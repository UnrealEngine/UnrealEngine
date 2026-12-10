// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderBuildFunction.h"

#include "Algo/AnyOf.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/SharedString.h"
#include "DerivedDataBuildFunction.h"
#include "DerivedDataBuildFunctionFactory.h"
#include "DerivedDataBuildVersion.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataCachePolicy.h"
#include "DerivedDataValueId.h"
#include "HAL/PlatformMisc.h"
#include "Interfaces/IShaderFormat.h"
#include "IO/IoHash.h"
#include "Logging/LogMacros.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/CompactBinaryWriter.h"
#include "ShaderBuildSchema.h"
#include "ShaderCompileWorkerUtil.h"
#include "ShaderCompilerCore.h"
#include "ShaderCompilerJobTypes.h"
#include "Tasks/Pipe.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

DEFINE_LOG_CATEGORY_STATIC(LogShaderBuild, Log, All);

// Version for the build code and the schema. Shader formats and compilers are covered by IShaderFormat::GetVersion.
static constexpr FGuid ShaderBuildFunctionVersion("5d0f1ac4-6f4e-4f0a-9f3b-0b6a9c1d2e77");
static constexpr FGuid ShaderSingleBuildFunctionVersion("3c61f0e9-8d2a-4b47-a1f5-7e09c4d2b813");
static constexpr FGuid ShaderPipelineBuildFunctionVersion("a7e2c94b-31d8-4b6e-9c05-5f8d1e3b7a62");

namespace UE::ShaderBuild
{

/** Parameter structures are a bounded set, so closures are kept for the lifetime of the process, keyed by hash. */
static TSharedPtr<const FParameterStructures> FindOrReadParameterStructures(const FSharedBuffer& Blob, FString& OutError)
{
	static FMutex Mutex;
	static TMap<FIoHash, TSharedPtr<const FParameterStructures>> Cache;

	const FIoHash Hash = FIoHash::HashBuffer(Blob);
	{
		TUniqueLock Lock(Mutex);
		if (const TSharedPtr<const FParameterStructures>* Existing = Cache.Find(Hash))
		{
			return *Existing;
		}
	}

	TSharedPtr<const FParameterStructures> Read = FParameterStructures::Read(Blob, OutError);
	if (!Read)
	{
		return nullptr;
	}

	TUniqueLock Lock(Mutex);
	// Keep the first if a concurrent build added it, so that every build shares one instance.
	return Cache.FindOrAdd(Hash, MoveTemp(Read));
}

/**
 * Writes the output of a job with its compile time moved to the metadata of the build.
 *
 * The compile time differs on every run. A value must depend only on the inputs of the build, whereas metadata may be
 * non-deterministic, so the output is written with a zero compile time and the host restores it from the metadata.
 */
static FSharedBuffer WriteJobOutput(DerivedData::FBuildContext& Context, FShaderCompileJob& Job, int32 StageIndex)
{
	TCbWriter<32> CompileTime;
	CompileTime.AddFloat(Job.Output.CompileTime);
	if (StageIndex == INDEX_NONE)
	{
		Context.AddMeta(CompileTimeKey, CompileTime.Save());
	}
	else
	{
		Context.AddMeta(MakeStageKey(CompileTimeKey, StageIndex), CompileTime.Save());
	}

	Job.Output.CompileTime = 0.0;
	if (Job.SecondaryOutput.IsValid())
	{
		Job.SecondaryOutput->CompileTime = 0.0;
	}
	return WriteOutput(Job);
}

static FSharedBuffer FindJobInput(const DerivedData::FBuildContext& Context, FAnsiStringView Key, int32 StageIndex)
{
	return StageIndex == INDEX_NONE ? Context.FindInput(Key) : Context.FindInput(MakeStageKey(Key, StageIndex));
}

static bool LoadJobInputs(
	const DerivedData::FBuildContext& Context,
	int32 StageIndex,
	FShaderCompileJob& Job,
	TArray<TSharedPtr<const FParameterStructures>>& OutParameterStructures,
	FString& OutError)
{
	auto LoadSource = [&Context, StageIndex](FAnsiStringView Key, FShaderPreprocessOutput& PreprocessOutput) -> bool
	{
		const FSharedBuffer Source = FindJobInput(Context, Key, StageIndex);
		if (Source.IsNull())
		{
			return false;
		}
		TArray<uint8>& Compressed = PreprocessOutput.EditSource().EditCompressed();
		Compressed.Reset();
		Compressed.Append(static_cast<const uint8*>(Source.GetData()), int32(Source.GetSize()));
		return !Compressed.IsEmpty();
	};

	if (!LoadSource(SourceKey, Job.PreprocessOutput))
	{
		OutError = "Missing source input.";
		return false;
	}
	if (Job.SecondaryPreprocessOutput && !LoadSource(SecondarySourceKey, *Job.SecondaryPreprocessOutput))
	{
		OutError = "Missing secondary source input.";
		return false;
	}

	if (const FSharedBuffer SharedEnvironment = FindJobInput(Context, SharedEnvironmentKey, StageIndex))
	{
		FShaderCompilerEnvironment Environment;
		if (!ReadSharedEnvironment(SharedEnvironment, Environment, OutError))
		{
			return false;
		}
		Job.Input.Environment.Merge(Environment);
	}

	if (const FSharedBuffer Blob = FindJobInput(Context, ParameterStructuresKey, StageIndex))
	{
		TSharedPtr<const FParameterStructures> ParameterStructures = FindOrReadParameterStructures(Blob, OutError);
		if (!ParameterStructures)
		{
			return false;
		}
		Job.Input.RootParametersStructure = ParameterStructures->GetRoot();
		OutParameterStructures.Add(MoveTemp(ParameterStructures));
	}

	return true;
}

static FGuid ComposeVersion(const FGuid& KindVersion, const FGuid& ModuleVersion, FName Format, uint32 FormatVersion)
{
	DerivedData::FBuildVersionBuilder Builder;
	Builder << ShaderBuildFunctionVersion;
	Builder << KindVersion;
	Builder << UE_SHADER_CACHE_VERSION;
	Builder << ShaderCompileWorkerInputVersion;
	Builder << ShaderCompileWorkerOutputVersion;
	Builder << ModuleVersion;
	Builder << Format; // Format name is part of the version because formats can share a FormatVersion.
	Builder << FormatVersion;
	return Builder.Build();
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

class FShaderBuildPipe
{
public:
	void Launch(DerivedData::FBuildContext& Context, TUniqueFunction<void ()>&& Build);
	void Cancel(DerivedData::FBuildContext& Context);

private:
	struct FQueuedBuild
	{
		uint64 Id = 0;
		Tasks::FTask Task;
	};

	Tasks::FPipe Pipe{TEXT("ShaderBuildPipe")};
	FMutex Mutex;
	TMap<DerivedData::FBuildContext*, FQueuedBuild> QueuedBuilds;
	DerivedData::FBuildContext* ExecutingContext = nullptr;
	Tasks::FTask ExecutingTask;
	uint64 LastId = 0;
};

void FShaderBuildPipe::Launch(DerivedData::FBuildContext& Context, TUniqueFunction<void ()>&& Build)
{
	Context.BeginAsyncBuild();

	Tasks::FTaskEvent QueuedEvent(TEXT("ShaderBuildQueued"));
	{
		TUniqueLock LaunchLock(Mutex);
		const uint64 Id = ++LastId;
		Tasks::FTask Task = Pipe.Launch(TEXT("ShaderBuild"), [this, &Context, Id, Build = MoveTemp(Build)]
		{
			{
				TUniqueLock Lock(Mutex);
				FQueuedBuild* QueuedBuild = QueuedBuilds.Find(&Context);
				if (!QueuedBuild || QueuedBuild->Id != Id)
				{
					return;
				}
				ExecutingContext = &Context;
				ExecutingTask = MoveTemp(QueuedBuild->Task);
				QueuedBuilds.Remove(&Context);
			}

			Build();
			Context.EndAsyncBuild();

			TUniqueLock Lock(Mutex);
			ExecutingContext = nullptr;
			ExecutingTask = {};
		}, Tasks::Prerequisites(QueuedEvent));

		QueuedBuilds.Add(&Context, FQueuedBuild{Id, MoveTemp(Task)});
	}
	QueuedEvent.Trigger();
}

void FShaderBuildPipe::Cancel(DerivedData::FBuildContext& Context)
{
	bool bWasQueued = false;
	Tasks::FTask Task;
	{
		TUniqueLock Lock(Mutex);
		if (QueuedBuilds.Remove(&Context))
		{
			bWasQueued = true;
		}
		else if (ExecutingContext == &Context)
		{
			Task = ExecutingTask;
		}
	}

	if (bWasQueued)
	{
		Context.EndAsyncBuild();
	}
	else if (Task.IsValid())
	{
		Task.Wait();
	}
}

static FShaderBuildPipe& GetShaderBuildPipe()
{
	static FShaderBuildPipe Pipe;
	return Pipe;
}

/**
 * Whether a shader build compiles on the thread that calls it instead of taking its turn on the shader build pipe.
 *
 * A build worker does, so that it compiles as many shaders at once as it is given builds. To make a worker compile
 * one shader at a time, set UE_DDB_PARALLEL_SHADER_COMPILES=0 in its environment. The compute runner chooses the
 * command line of the worker, which leaves the environment as the way to configure it.
 *
 * The editor always compiles one shader at a time.
 */
static bool ShouldBuildOnCallingThread()
{
#if IS_PROGRAM
	static const bool bEnabled = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_DDB_PARALLEL_SHADER_COMPILES")) != TEXT("0");
	return bEnabled;
#else
	return false;
#endif
}

/**
 * Executes a build on the calling thread and adds an error to the build if the shader compiler reported a failure.
 *
 * A shader format reports a failure of its compiler, such as a crash or running out of memory, through FSCWErrorCode.
 * The scope keeps what this build reports apart from every other build, whichever thread executes it.
 */
static void ExecuteAndReportCompilerFailure(DerivedData::FBuildContext& Context, TFunctionRef<void ()> Execute)
{
	FSCWErrorCode::FScope ErrorScope;
	Execute();
	if (FSCWErrorCode::IsSet() && FSCWErrorCode::Get() != FSCWErrorCode::Success)
	{
		Context.AddError(FString::Printf(TEXT("Shader compiler failure (code %d): %s"),
			int32(FSCWErrorCode::Get()), *FSCWErrorCode::GetInfo()));
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Base of the Compile<Format>Shader and Compile<Format>ShaderPipeline build functions of one shader format.
 *
 * The version is composed once, at construction, and tracks only the version of one format.
 */
class FShaderBuildFunctionBase : public DerivedData::IBuildFunction
{
public:
	const FUtf8SharedString& GetName() const final
	{
		return Name;
	}

	FGuid GetVersion() const final
	{
		return Version;
	}

	void Build(DerivedData::FBuildContext& Context) const final
	{
		TUniqueFunction<void ()> Execute = [this, &Context]
		{
			ExecuteAndReportCompilerFailure(Context, [this, &Context] { ExecuteBuild(Context); });
		};

		if (ShouldBuildOnCallingThread())
		{
			Execute();
		}
		else
		{
			GetShaderBuildPipe().Launch(Context, MoveTemp(Execute));
		}
	}

	void CancelAsyncBuild(DerivedData::FBuildContext& Context) const final
	{
		GetShaderBuildPipe().Cancel(Context);
	}

	bool CheckFormat(FName JobFormat, uint32 HostFormatVersion, FString& OutError) const;

protected:
	FShaderBuildFunctionBase(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, EShaderBuildFunction Kind, const FGuid& ModuleVersion);
	void ConfigureBuild(DerivedData::FBuildConfigContext& Context) const;

	virtual void ExecuteBuild(DerivedData::FBuildContext& Context) const = 0;

	const IShaderFormat& ShaderFormat;
	const FName Format;
	const uint32 FormatVersion;

private:
	const FUtf8SharedString Name;
	const FGuid Version;
};

FShaderBuildFunctionBase::FShaderBuildFunctionBase(
	const IShaderFormat& InShaderFormat,
	FName InFormat,
	uint32 InFormatVersion,
	EShaderBuildFunction Kind,
	const FGuid& ModuleVersion)
	: ShaderFormat(InShaderFormat)
	, Format(InFormat)
	, FormatVersion(InFormatVersion)
	, Name(MakeShaderBuildFunctionName(InFormat, Kind))
	, Version(ComposeVersion(
		Kind == EShaderBuildFunction::Pipeline ? ShaderPipelineBuildFunctionVersion : ShaderSingleBuildFunctionVersion,
		ModuleVersion,
		InFormat,
		InFormatVersion))
{
}

void FShaderBuildFunctionBase::ConfigureBuild(DerivedData::FBuildConfigContext& Context) const
{
	using namespace DerivedData;

	Context.SetTypeName(UTF8TEXTVIEW("Shader"));
	Context.SetCacheBucket(FCacheBucket(ANSITEXTVIEW("ShaderBuild")));
	Context.SetCachePolicyMask(~ECachePolicy::Default);
}

bool FShaderBuildFunctionBase::CheckFormat(FName JobFormat, uint32 HostFormatVersion, FString& OutError) const
{
	if (JobFormat != Format)
	{
		OutError = WriteToString<128>("Shader format ", JobFormat, " does not match the format ", Format, " of this function.");
		return false;
	}

	if (HostFormatVersion != FormatVersion)
	{
		OutError = WriteToString<128>("Mismatched shader version for format ", Format, ". "
			"Function has version ", FormatVersion, " but the job expects version ", HostFormatVersion, ".");
		return false;
	}
	return true;
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** Compiles one preprocessed shader. */
class FShaderBuildFunction final : public FShaderBuildFunctionBase
{
public:
	FShaderBuildFunction(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, const FGuid& ModuleVersion);
	void Configure(DerivedData::FBuildConfigContext& Context) const final;

protected:
	void ExecuteBuild(DerivedData::FBuildContext& Context) const final;
};

FShaderBuildFunction::FShaderBuildFunction(const IShaderFormat& InShaderFormat, FName InFormat, uint32 InFormatVersion, const FGuid& ModuleVersion)
	: FShaderBuildFunctionBase(InShaderFormat, InFormat, InFormatVersion, EShaderBuildFunction::Shader, ModuleVersion)
{
}

void FShaderBuildFunction::Configure(DerivedData::FBuildConfigContext& Context) const
{
	ConfigureBuild(Context);
}

void FShaderBuildFunction::ExecuteBuild(DerivedData::FBuildContext& Context) const
{
	using namespace DerivedData;

	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderBuildFunction::ExecuteBuild);

	FShaderCompileJob Job;
	FString Error;

	uint32 HostFormatVersion = 0;
	if (!ReadConstants(Context.FindConstant(ConstantsKey), Job, HostFormatVersion, Error) ||
		!CheckFormat(Job.Input.ShaderFormat, HostFormatVersion, Error))
	{
		Context.AddError(Error);
		return;
	}

	TArray<TSharedPtr<const FParameterStructures>> ParameterStructures;
	if (!LoadJobInputs(Context, INDEX_NONE, Job, ParameterStructures, Error))
	{
		Context.AddError(Error);
		return;
	}

	CompileShader({ &ShaderFormat }, Job);

	static const FValueId OutputId = FValueId::FromName(OutputKey);
	Context.AddValue(OutputId, WriteJobOutput(Context, Job, INDEX_NONE));
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/** Compiles the preprocessed stages of a shader pipeline together. */
class FShaderPipelineBuildFunction final : public FShaderBuildFunctionBase
{
public:
	FShaderPipelineBuildFunction(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, const FGuid& ModuleVersion);
	void Configure(DerivedData::FBuildConfigContext& Context) const final;

protected:
	void ExecuteBuild(DerivedData::FBuildContext& Context) const final;
};

FShaderPipelineBuildFunction::FShaderPipelineBuildFunction(const IShaderFormat& InShaderFormat, FName InFormat, uint32 InFormatVersion, const FGuid& ModuleVersion)
	: FShaderBuildFunctionBase(InShaderFormat, InFormat, InFormatVersion, EShaderBuildFunction::Pipeline, ModuleVersion)
{
}

void FShaderPipelineBuildFunction::Configure(DerivedData::FBuildConfigContext& Context) const
{
	ConfigureBuild(Context);
}

void FShaderPipelineBuildFunction::ExecuteBuild(DerivedData::FBuildContext& Context) const
{
	using namespace DerivedData;

	TRACE_CPUPROFILER_EVENT_SCOPE(FShaderPipelineBuildFunction::ExecuteBuild);

	FString PipelineName;
	FString Error;
	uint32 HostFormatVersion = 0;
	TUniquePtr<FShaderPipelineCompileJob> Job = ReadPipelineConstants(Context.FindConstant(ConstantsKey), PipelineName, HostFormatVersion, Error);
	if (!Job || !CheckFormat(Job->StageJobs[0]->Input.ShaderFormat, HostFormatVersion, Error))
	{
		Context.AddError(Error);
		return;
	}

	TArray<TSharedPtr<const FParameterStructures>> ParameterStructures;
	for (int32 StageIndex = 0; StageIndex < Job->StageJobs.Num(); ++StageIndex)
	{
		if (!LoadJobInputs(Context, StageIndex, *Job->StageJobs[StageIndex], ParameterStructures, Error))
		{
			Context.AddError(WriteToString<256>(TEXT("Pipeline '"), PipelineName, TEXT("' stage "), StageIndex, TEXT(": "), Error));
			return;
		}
	}

	CompileShaderPipeline({ &ShaderFormat }, Job.Get());

	for (int32 StageIndex = 0; StageIndex < Job->StageJobs.Num(); ++StageIndex)
	{
		Context.AddValue(FValueId::FromName(MakeStageKey(OutputKey, StageIndex)), WriteJobOutput(Context, *Job->StageJobs[StageIndex], StageIndex));
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * Names of the functions registered by every FShaderBuildFunctions.
 *
 * A name may have one function for each version of its format, and is rejected for any other format.
 */
struct FRegisteredFunctionNames
{
	struct FOwner
	{
		FName Format;
		int32 FunctionCount = 0;
	};

	FMutex Mutex;
	TMap<FUtf8SharedString, FOwner> Names;
};

static FRegisteredFunctionNames& GetRegisteredFunctionNames()
{
	static FRegisteredFunctionNames RegisteredNames;
	return RegisteredNames;
}

FShaderBuildFunctions::FShaderBuildFunctions() = default;

FShaderBuildFunctions::~FShaderBuildFunctions()
{
	Unregister();
}

void FShaderBuildFunctions::Register(TNotNull<const IShaderFormat*> ShaderFormat, const FGuid& ModuleVersion)
{
	if (!ShaderFormat->CanCompileBinaryShaders())
	{
		return;
	}

	TArray<FName> SupportedFormats;
	ShaderFormat->GetSupportedFormats(SupportedFormats);
	TArray<FShaderBuildFunctionFormat> Formats;
	Formats.Reserve(SupportedFormats.Num());
	for (const FName Format : SupportedFormats)
	{
		Formats.Add({Format, ShaderFormat->GetVersion(Format)});
	}
	Register(ShaderFormat, ModuleVersion, Formats);
}

void FShaderBuildFunctions::Register(TNotNull<const IShaderFormat*> ShaderFormat, const FGuid& ModuleVersion, TConstArrayView<FShaderBuildFunctionFormat> Formats)
{
	using namespace DerivedData;

	if (!ShaderFormat->CanCompileBinaryShaders())
	{
		return;
	}

	// The name is reserved before the factory is constructed because the factory registers the function on construction.
	FRegisteredFunctionNames& RegisteredNames = GetRegisteredFunctionNames();
	const auto TryReserveName = [&RegisteredNames](FName Format, EShaderBuildFunction Kind)
	{
		const FUtf8SharedString Name = MakeShaderBuildFunctionName(Format, Kind);
		bool bIsOwnedByAnotherFormat = false;
		{
			TUniqueLock Lock(RegisteredNames.Mutex);
			FRegisteredFunctionNames::FOwner& Owner = RegisteredNames.Names.FindOrAdd(Name);
			if (Owner.FunctionCount == 0)
			{
				Owner.Format = Format;
			}
			bIsOwnedByAnotherFormat = Owner.Format != Format;
			if (!bIsOwnedByAnotherFormat)
			{
				++Owner.FunctionCount;
			}
		}
		UE_CLOGF(bIsOwnedByAnotherFormat, LogShaderBuild, Error,
			"Build function %ls is already registered. Shader formats must have distinct names after normalization.", *FString(FUtf8StringView(Name)));
		return !bIsOwnedByAnotherFormat;
	};

	for (int32 Index = 0; Index < Formats.Num(); ++Index)
	{
		const FShaderBuildFunctionFormat& Format = Formats[Index];
		const bool bIsDuplicate = Algo::AnyOf(Formats.Left(Index), [&Format](const FShaderBuildFunctionFormat& Previous)
		{
			return Previous.Format == Format.Format && Previous.FormatVersion == Format.FormatVersion;
		});
		if (bIsDuplicate)
		{
			continue;
		}

		if (TryReserveName(Format.Format, EShaderBuildFunction::Shader))
		{
			Factories.Add(MakeUnique<TBuildFunctionFactory<FShaderBuildFunction>>(*ShaderFormat, Format.Format, Format.FormatVersion, ModuleVersion));
		}
		if (TryReserveName(Format.Format, EShaderBuildFunction::Pipeline))
		{
			Factories.Add(MakeUnique<TBuildFunctionFactory<FShaderPipelineBuildFunction>>(*ShaderFormat, Format.Format, Format.FormatVersion, ModuleVersion));
		}
	}
}

void FShaderBuildFunctions::Unregister()
{
	if (!Factories.IsEmpty())
	{
		FRegisteredFunctionNames& RegisteredNames = GetRegisteredFunctionNames();
		TUniqueLock Lock(RegisteredNames.Mutex);
		for (const TUniquePtr<DerivedData::IBuildFunctionFactory>& Factory : Factories)
		{
			const FUtf8SharedString& Name = Factory->GetFunction().GetName();
			if (FRegisteredFunctionNames::FOwner* Owner = RegisteredNames.Names.Find(Name); Owner && --Owner->FunctionCount == 0)
			{
				RegisteredNames.Names.Remove(Name);
			}
		}
		Factories.Empty();
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

#if WITH_LOW_LEVEL_TESTS

// Declared in ShaderBuildTests.cpp, which is the only caller, to keep the function types private to this file.

void TestShaderBuildFunction(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, const FGuid& ModuleVersion, TFunctionRef<void (const DerivedData::IBuildFunction&)> Visitor)
{
	const FShaderBuildFunction Function(ShaderFormat, Format, FormatVersion, ModuleVersion);
	Visitor(Function);
}

void TestShaderPipelineBuildFunction(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, const FGuid& ModuleVersion, TFunctionRef<void (const DerivedData::IBuildFunction&)> Visitor)
{
	const FShaderPipelineBuildFunction Function(ShaderFormat, Format, FormatVersion, ModuleVersion);
	Visitor(Function);
}

bool TestCheckShaderBuildFunctionFormat(const IShaderFormat& ShaderFormat, FName Format, uint32 FormatVersion, FName JobFormat, uint32 HostFormatVersion, FString& OutError)
{
	const FShaderBuildFunction Function(ShaderFormat, Format, FormatVersion, FGuid());
	return Function.CheckFormat(JobFormat, HostFormatVersion, OutError);
}

FGuid TestComposeShaderBuildFunctionVersion(const FGuid& KindVersion, const FGuid& ModuleVersion, FName Format, uint32 FormatVersion)
{
	return ComposeVersion(KindVersion, ModuleVersion, Format, FormatVersion);
}

void TestExecuteAndReportShaderCompilerFailure(DerivedData::FBuildContext& Context, TFunctionRef<void ()> Execute)
{
	ExecuteAndReportCompilerFailure(Context, Execute);
}

#endif // WITH_LOW_LEVEL_TESTS

} // UE::ShaderBuild
