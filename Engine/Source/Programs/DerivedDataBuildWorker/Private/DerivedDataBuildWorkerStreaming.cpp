// Copyright Epic Games, Inc. All Rights Reserved.

#include "DerivedDataBuildWorkerStreaming.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Compression/CompressedBuffer.h"
#include "Compression/OodleDataCompression.h"
#include "Containers/Array.h"
#include "Containers/SharedString.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "Containers/Utf8String.h"
#include "DerivedDataBuild.h"
#include "DerivedDataBuildAction.h"
#include "DerivedDataBuildFunctionRegistry.h"
#include "DerivedDataBuildInputs.h"
#include "DerivedDataBuildOutput.h"
#include "DerivedDataBuildSession.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataValue.h"
#include "HAL/PlatformAffinity.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "IO/IoHash.h"
#include "Logging/LogMacros.h"
#include "Memory/MemoryView.h"
#include "Memory/SharedBuffer.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Serialization/CompactBinaryValidation.h"
#include "Serialization/CompactBinaryWriter.h"
#include "String/BytesToHex.h"

#include <atomic>

// zencomputeclient.h and zencomputeclient_dynamic.h are copied verbatim from the zen repository
// (src/zencompute-client/include/zencompute-client at zen commit 5d838951a). Update them from zen
// rather than editing them here. The dynamic loader includes the platform loader headers itself,
// so on Windows it must come after UE's Windows header wrapper.
#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#endif
#include "ZenCompute/zencomputeclient_dynamic.h"

namespace UE::DerivedData
{

DEFINE_LOG_CATEGORY_STATIC(LogDerivedDataBuildWorkerStreaming, Log, All);

// Exit codes for a streaming launch that cannot serve actions, matching the zen reference worker.
// There is no fallback to file mode, because a streaming launch has no file mode arguments.
static constexpr int32 StreamingExitLoadFailed = 3;
static constexpr int32 StreamingExitConnectFailed = 4;

// Exit code for an action whose inputs or outputs could not be transferred. Build errors are not
// reported this way: they complete with exit code 0 and travel in the build output object, as they
// do in Build.output in file mode, because a non-zero exit code discards every output.
static constexpr int32 StreamingActionTransferFailed = 1;

// Name of the output that carries the build output object. Each value is written as an output
// named by its value id in hex, which this name cannot be. Must match the remote build executor.
static constexpr FUtf8StringView StreamingBuildOutputName = UTF8TEXTVIEW("BuildOutput");

// Environment variable that overrides how many actions the worker takes at once.
static constexpr const TCHAR* StreamingMaxConcurrentActionsVariable = TEXT("UE_DDB_STREAMING_MAX_CONCURRENT_ACTIONS");

// The runner clamps the announced concurrency to this; more needs more worker processes.
static constexpr uint32 StreamingMaxConcurrentActionsCeiling = 64;

// Build functions such as shader compilers can need more stack than a default thread has.
static constexpr uint32 StreamingActionThreadStackSize = 8 * 1024 * 1024;

uint32 GetStreamingBuildWorkerApiVersion()
{
	return ZCC_API_VERSION;
}

static FUtf8String ToUtf8(FStringView Text)
{
	const FTCHARToUTF8 Utf8(Text.GetData(), Text.Len());
	return FUtf8String(FUtf8StringView(reinterpret_cast<const UTF8CHAR*>(Utf8.Get()), Utf8.Length()));
}

static FUtf8StringView ToUtf8View(const char* Text)
{
	return FUtf8StringView(reinterpret_cast<const UTF8CHAR*>(Text));
}

static uint32 GetMaxConcurrentActions()
{
	int32 MaxConcurrentActions = FPlatformMisc::NumberOfCoresIncludingHyperthreads();
	const FString Override = FPlatformMisc::GetEnvironmentVariable(StreamingMaxConcurrentActionsVariable);
	if (!Override.IsEmpty())
	{
		LexFromString(MaxConcurrentActions, *Override);
	}
	return uint32(FMath::Clamp<int32>(MaxConcurrentActions, 1, StreamingMaxConcurrentActionsCeiling));
}

class FStreamingBuildWorker
{
public:
	int32 Run(const FString& Endpoint);

private:
	/** An action that has been received from the runner and not yet completed or released. */
	struct FActiveAction
	{
		/** Null once the action has been completed or released. Only accessed with Lock held. */
		ZccAction* Handle = nullptr;
		FMutex Lock;
	};

	void ServeActions();
	void WatchForCancellation();
	void ExecuteAction(ZccAction* Handle);

	bool ReadAction(ZccAction* Handle, const FSharedString& Name, FOptionalBuildAction& OutAction, FOptionalBuildInputs& OutInputs, FStringBuilderBase& OutError);
	bool ReadInput(ZccAction* Handle, uint32 Index, uint64 RawSize, FSharedBuffer& OutData, FStringBuilderBase& OutError);
	bool WriteBuildOutput(ZccAction* Handle, const FBuildOutput& Output, FStringBuilderBase& OutError);
	bool WriteOutput(ZccAction* Handle, FUtf8StringView Name, FMemoryView Data, FStringBuilderBase& OutError);

	FUtf8StringView GetLastError() const { return ToUtf8View(Api.LastErrorMessage()); }

	ZccApi Api{};
	ZccConnection* Connection = nullptr;

	FMutex ActiveActionsLock;
	TArray<FActiveAction*> ActiveActions;
	std::atomic<bool> bServing = true;
};

int32 FStreamingBuildWorker::Run(const FString& Endpoint)
{
	// The runner plants the library next to the worker executable.
	FString LibraryDir = FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir());
	FPaths::NormalizeDirectoryName(LibraryDir);
	FPaths::MakePlatformFilename(LibraryDir);

	char LoadError[1024];
	if (!ZccLoadApi(TCHAR_TO_UTF8(*LibraryDir), &Api, LoadError, sizeof(LoadError)))
	{
		UE_LOGF(LogDerivedDataBuildWorkerStreaming, Error, "Failed to load the zencompute-client library: %s", LoadError);
		return StreamingExitLoadFailed;
	}
	ON_SCOPE_EXIT { ZccUnloadApi(&Api); };

	// Announce the same build system and function versions that the -Version= pass reports, since
	// the runner only offers an action whose [Function, FunctionVersion, BuildSystemVersion] match.
	IBuild& BuildSystem = GetBuild();
	const FUtf8String WorkerName = ToUtf8(FPlatformProcess::ExecutableName());
	const FUtf8String BuildSystemVersion = ToUtf8(BuildSystem.GetVersion().ToString(EGuidFormats::DigitsWithHyphensLower));
	TArray<FUtf8String> FunctionNames;
	TArray<FUtf8String> FunctionVersions;
	BuildSystem.GetFunctionRegistry().IterateFunctionVersions([&FunctionNames, &FunctionVersions](FUtf8StringView Name, const FGuid& Version)
	{
		FunctionNames.Emplace(Name);
		FunctionVersions.Add(ToUtf8(Version.ToString(EGuidFormats::DigitsWithHyphensLower)));
	});
	TArray<ZccFunctionDesc> Functions;
	for (int32 Index = 0; Index < FunctionNames.Num(); ++Index)
	{
		Functions.Add({reinterpret_cast<const char*>(*FunctionNames[Index]), reinterpret_cast<const char*>(*FunctionVersions[Index])});
	}

	const uint32 MaxConcurrentActions = GetMaxConcurrentActions();
	const ZccWorkerDesc Worker
	{
		reinterpret_cast<const char*>(*WorkerName),
		reinterpret_cast<const char*>(*BuildSystemVersion),
		MaxConcurrentActions,
		uint32(Functions.Num()),
		Functions.GetData(),
	};

	// The endpoint carries a secret token, so it is never logged.
	if (Api.Connect(TCHAR_TO_UTF8(*Endpoint), &Worker, &Connection) != ZCC_OK)
	{
		UE_LOGF(LogDerivedDataBuildWorkerStreaming, Error, "Failed to connect to the compute runner: %s", Api.LastErrorMessage());
		return StreamingExitConnectFailed;
	}

	UE_LOGF(LogDerivedDataBuildWorkerStreaming, Display, "Serving %d build functions with up to %u concurrent actions.",
		Functions.Num(), MaxConcurrentActions);

	// One thread per concurrent action. Each runs its builds inline at blocking priority, so the
	// number of builds in progress is bounded by the concurrency announced to the runner.
	// FThread applies its affinity to every thread, and the default affinity is processor group 0.
	// On a machine with more than one processor group, such as one with more than 64 logical
	// processors on Windows, that would confine every action thread of every worker process to the
	// first group, so spread the action threads across the groups instead.
	const uint16 ProcessorGroupCount = FMath::Max<uint16>(FPlatformMisc::GetProcessorGroupDesc().NumProcessorGroups, 1);
	FThread CancellationWatcher(TEXT("StreamingBuildWorkerCancellation"), [this] { WatchForCancellation(); });
	TArray<FThread> ActionThreads;
	ActionThreads.Reserve(MaxConcurrentActions);
	for (uint32 Index = 0; Index < MaxConcurrentActions; ++Index)
	{
		FThreadAffinity Affinity;
		Affinity.ProcessorGroup = uint16(Index % ProcessorGroupCount);
		ActionThreads.Emplace(TEXT("StreamingBuildWorker"), [this] { ServeActions(); }, StreamingActionThreadStackSize, TPri_Normal, Affinity);
	}

	// The action threads return once the runner says goodbye or the connection is lost.
	for (FThread& Thread : ActionThreads)
	{
		Thread.Join();
	}
	bServing = false;
	CancellationWatcher.Join();

	Api.Disconnect(Connection);
	Connection = nullptr;
	return 0;
}

void FStreamingBuildWorker::ServeActions()
{
	for (;;)
	{
		ZccAction* Handle = nullptr;
		if (Api.WaitForAction(Connection, -1, &Handle) != ZCC_OK)
		{
			return;
		}
		ExecuteAction(Handle);
	}
}

void FStreamingBuildWorker::WatchForCancellation()
{
	while (bServing)
	{
		FPlatformProcess::Sleep(0.1f);

		TUniqueLock Lock(ActiveActionsLock);
		for (FActiveAction* Action : ActiveActions)
		{
			// Skip an action that is busy transferring data; it is checked again on the next pass.
			if (!Action->Lock.TryLock())
			{
				continue;
			}
			ON_SCOPE_EXIT { Action->Lock.Unlock(); };

			// A running build cannot be interrupted. Release a cancelled action straight away, so the
			// runner frees its slot rather than killing this process, with every other action in it,
			// once its cancellation grace period expires. The build's result is discarded.
			if (Action->Handle && Api.ActionIsCancelled(Action->Handle))
			{
				Api.ActionRelease(Action->Handle);
				Action->Handle = nullptr;
			}
		}
	}
}

void FStreamingBuildWorker::ExecuteAction(ZccAction* Handle)
{
	FActiveAction Action;
	Action.Handle = Handle;
	{
		TUniqueLock Lock(ActiveActionsLock);
		ActiveActions.Add(&Action);
	}
	ON_SCOPE_EXIT
	{
		TUniqueLock Lock(ActiveActionsLock);
		ActiveActions.RemoveSingleSwap(&Action);
	};

	const FSharedString Name(WriteToString<64>(TEXT("ZenCompute/"), Api.ActionId(Handle)).ToView());

	FOptionalBuildAction BuildAction;
	FOptionalBuildInputs BuildInputs;
	{
		TUniqueLock Lock(Action.Lock);
		if (!Action.Handle)
		{
			return;
		}
		TStringBuilder<256> Error;
		if (!ReadAction(Action.Handle, Name, BuildAction, BuildInputs, Error))
		{
			UE_LOGF(LogDerivedDataBuildWorkerStreaming, Error, "Failed to read action '%ls': %ls", *Name, *Error);
			Api.ActionComplete(Action.Handle, StreamingActionTransferFailed, TCHAR_TO_UTF8(*Error));
			Action.Handle = nullptr;
			return;
		}
	}

	// The inputs are provided, so the build needs no input resolver.
	FOptionalBuildOutput Output;
	{
		FBuildSession Session = GetBuild().CreateSession(TEXTVIEW("StreamingBuildWorker"));
		FRequestOwner Owner(EPriority::Blocking);
		Session.Build(BuildAction.Get(), BuildInputs, EBuildPolicy::BuildLocal, Owner,
			[&Output](FBuildCompleteParams&& Params) { Output = MoveTemp(Params.Output); });
		Owner.Wait();
	}

	TUniqueLock Lock(Action.Lock);
	if (!Action.Handle)
	{
		// The action was cancelled and released while it was building.
		return;
	}

	TStringBuilder<256> Error;
	if (Output.IsNull())
	{
		Error << TEXT("build completed without an output");
	}
	else if (WriteBuildOutput(Action.Handle, Output.Get(), Error))
	{
		Api.ActionComplete(Action.Handle, 0, nullptr);
		Action.Handle = nullptr;
		return;
	}

	UE_LOGF(LogDerivedDataBuildWorkerStreaming, Error, "Failed to complete action '%ls': %ls", *Name, *Error);
	Api.ActionComplete(Action.Handle, StreamingActionTransferFailed, TCHAR_TO_UTF8(*Error));
	Action.Handle = nullptr;
}

bool FStreamingBuildWorker::ReadAction(
	ZccAction* Handle,
	const FSharedString& Name,
	FOptionalBuildAction& OutAction,
	FOptionalBuildInputs& OutInputs,
	FStringBuilderBase& OutError)
{
	// Rebuild the action from what the runner provides. The function and build system versions come
	// from the local registry, which the runner has already matched against the action's versions.
	IBuild& BuildSystem = GetBuild();
	const FUtf8SharedString Function(ToUtf8View(Api.ActionFunction(Handle)));
	FBuildActionBuilder ActionBuilder = BuildSystem.CreateAction(Name, Function);
	FBuildInputsBuilder InputsBuilder = BuildSystem.CreateInputs(Name);

	// The parameters are the action's Constants object as a compact binary field with its type, which
	// may be uniform. Runners before zen d0f566eae also included the field name, which is accepted
	// too, as is an object without a field type.
	const void* ConstantsData = nullptr;
	uint64 ConstantsSize = 0;
	if (Api.ActionParameters(Handle, &ConstantsData, &ConstantsSize) != ZCC_OK)
	{
		OutError << TEXT("failed to get the action constants: ") << GetLastError();
		return false;
	}
	if (ConstantsSize > 0)
	{
		const FMemoryView ConstantsView = MakeMemoryView(ConstantsData, ConstantsSize);
		FCbObjectView Constants;
		if (ValidateCompactBinary(ConstantsView, ECbValidateMode::Default) == ECbValidateError::None &&
			FCbFieldView(ConstantsData).IsObject())
		{
			Constants = FCbFieldView(ConstantsData).AsObjectView();
		}
		else if (ValidateCompactBinary(ConstantsView, ECbValidateMode::Default, ECbFieldType::Object) == ECbValidateError::None)
		{
			Constants = FCbObjectView(ConstantsData, ECbFieldType::Object);
		}
		else
		{
			OutError << TEXT("the action constants are not a valid compact binary object (") << ConstantsSize << TEXT(" bytes, starting ");
			UE::String::BytesToHex(MakeArrayView(static_cast<const uint8*>(ConstantsData), int32(FMath::Min<uint64>(ConstantsSize, 16))), OutError);
			OutError << TEXT(")");
			return false;
		}
		for (FCbFieldView Constant : Constants)
		{
			ActionBuilder.AddConstant(Constant.GetName(), FCbObject::Clone(Constant.AsObjectView()));
		}
	}

	const uint32 InputCount = Api.ActionInputCount(Handle);
	for (uint32 Index = 0; Index < InputCount; ++Index)
	{
		const FUtf8StringView Key = ToUtf8View(Api.ActionInputName(Handle, Index));
		const uint64 RawSize = Api.ActionInputSize(Handle, Index);

		ZccHash Hash;
		if (Api.ActionInputHash(Handle, Index, &Hash) != ZCC_OK)
		{
			OutError << TEXT("failed to get the hash of input ") << Key << TEXT(": ") << GetLastError();
			return false;
		}
		FIoHash::ByteArray HashBytes;
		static_assert(sizeof(HashBytes) == sizeof(Hash.Bytes));
		FMemory::Memcpy(HashBytes, Hash.Bytes, sizeof(HashBytes));
		const FIoHash RawHash(HashBytes);

		FSharedBuffer RawData;
		if (!ReadInput(Handle, Index, RawSize, RawData, OutError))
		{
			return false;
		}

		// The build job checks each input against the hash and size declared in the action, so data
		// that does not match the runner's declared hash fails the build rather than being used.
		ActionBuilder.AddInput(Key, RawHash, RawSize);
		InputsBuilder.AddInput(Key, FCompressedBuffer::Compress(RawData, ECompressedBufferCompressor::NotSet, ECompressedBufferCompressionLevel::None));
	}

	OutAction = ActionBuilder.Build();
	OutInputs = InputsBuilder.Build();
	return true;
}

bool FStreamingBuildWorker::ReadInput(ZccAction* Handle, uint32 Index, uint64 RawSize, FSharedBuffer& OutData, FStringBuilderBase& OutError)
{
	const FUtf8StringView Key = ToUtf8View(Api.ActionInputName(Handle, Index));

	// Inputs are copied into memory owned by the build rather than used in place, because releasing
	// a cancelled action, which can happen while its build is running, unmaps its mapped inputs.
	const void* MappedData = nullptr;
	uint64 MappedSize = 0;
	if (Api.ActionMapInput(Handle, Index, &MappedData, &MappedSize) == ZCC_OK)
	{
		ON_SCOPE_EXIT { Api.ActionUnmapInput(Handle, Index); };
		if (MappedSize != RawSize)
		{
			OutError << TEXT("input ") << Key << TEXT(" is mapped with size ") << MappedSize << TEXT(", expected ") << RawSize;
			return false;
		}
		OutData = FSharedBuffer::Clone(MappedData, MappedSize);
		return true;
	}

	// Inputs that the runner did not hand over as a file are streamed over the connection.
	ZccStream* Stream = nullptr;
	if (Api.ActionOpenInput(Handle, Index, &Stream) != ZCC_OK)
	{
		OutError << TEXT("failed to open input ") << Key << TEXT(": ") << GetLastError();
		return false;
	}
	ON_SCOPE_EXIT { Api.StreamClose(Stream); };

	FUniqueBuffer Data = FUniqueBuffer::Alloc(RawSize);
	uint64 Offset = 0;
	while (Offset < RawSize)
	{
		uint64 BytesRead = 0;
		const ZccResult Result = Api.StreamRead(Stream, static_cast<uint8*>(Data.GetData()) + Offset, RawSize - Offset, &BytesRead);
		if (Result == ZCC_END_OF_STREAM)
		{
			break;
		}
		if (Result != ZCC_OK)
		{
			OutError << TEXT("failed to read input ") << Key << TEXT(": ") << GetLastError();
			return false;
		}
		Offset += BytesRead;
	}

	uint8 Extra = 0;
	uint64 ExtraRead = 0;
	if (Offset != RawSize || Api.StreamRead(Stream, &Extra, 1, &ExtraRead) != ZCC_END_OF_STREAM)
	{
		OutError << TEXT("input ") << Key << TEXT(" does not have its declared size of ") << RawSize << TEXT(" bytes");
		return false;
	}

	OutData = Data.MoveToShared();
	return true;
}

bool FStreamingBuildWorker::WriteBuildOutput(ZccAction* Handle, const FBuildOutput& Output, FStringBuilderBase& OutError)
{
	// The runner compresses each output and keys it by the hash of its raw bytes, which is the raw
	// hash that the build output object records for the value, so the submitter can match them up.
	for (const FValueWithId& Value : Output.GetValues())
	{
		if (!Value.HasData())
		{
			continue;
		}
		const FSharedBuffer RawData = Value.GetData().Decompress();
		if (RawData.GetSize() != Value.GetRawSize())
		{
			OutError << TEXT("failed to decompress value ") << Value.GetId();
			return false;
		}
		if (!WriteOutput(Handle, WriteToUtf8String<32>(Value.GetId()).ToView(), RawData.GetView(), OutError))
		{
			return false;
		}
	}

	// Saved as a compact binary field with its type, the same format as Build.output in file mode.
	FCbWriter Writer;
	Output.Save(Writer);
	FUniqueBuffer OutputObject = FUniqueBuffer::Alloc(Writer.GetSaveSize());
	Writer.Save(OutputObject.GetView());
	return WriteOutput(Handle, StreamingBuildOutputName, OutputObject.GetView(), OutError);
}

bool FStreamingBuildWorker::WriteOutput(ZccAction* Handle, FUtf8StringView Name, FMemoryView Data, FStringBuilderBase& OutError)
{
	const FUtf8String NullTerminatedName(Name);
	ZccStream* Stream = nullptr;
	if (Api.ActionOpenOutput(Handle, reinterpret_cast<const char*>(*NullTerminatedName), &Stream) != ZCC_OK)
	{
		OutError << TEXT("failed to open output ") << Name << TEXT(": ") << GetLastError();
		return false;
	}

	// Every output must be closed before the action completes, including after a failed write.
	const ZccResult WriteResult = Data.IsEmpty() ? ZCC_OK : Api.StreamWrite(Stream, Data.GetData(), Data.GetSize());
	const ZccResult CloseResult = Api.StreamClose(Stream);
	if (WriteResult != ZCC_OK || CloseResult != ZCC_OK)
	{
		OutError << TEXT("failed to write output ") << Name << TEXT(": ") << GetLastError();
		return false;
	}
	return true;
}

int32 RunStreamingBuildWorker(const FString& Endpoint)
{
	FStreamingBuildWorker Worker;
	return Worker.Run(Endpoint);
}

} // UE::DerivedData
