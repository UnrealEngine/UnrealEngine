// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
// (src/zencompute-client/include/zencompute-client at zen commit fd134090f). Update them from zen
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
static constexpr const char* StreamingBuildOutputName = "BuildOutput";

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

	bool ReadAction(ZccAction* Handle, const FSharedString& Name, FOptionalBuildAction& OutAction, FOptionalBuildInputs& OutInputs, FUtf8StringBuilderBase& OutError);
	bool ReadInput(ZccAction* Handle, uint32 Index, uint64 RawSize, FSharedBuffer& OutData, FUtf8StringBuilderBase& OutError);
	bool WriteBuildOutput(ZccAction* Handle, const FBuildOutput& Output, FUtf8StringBuilderBase& OutError);
	bool WriteCompressedOutput(ZccAction* Handle, const char* Name, const FCompressedBuffer& Data, FUtf8StringBuilderBase& OutError);
	bool WriteOutput(ZccAction* Handle, const char* Name, FMemoryView Data, FUtf8StringBuilderBase& OutError);

	FUtf8StringView GetLastError() const { return Api.LastErrorMessage(); }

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
	if (!ZccLoadApi(reinterpret_cast<const char*>(StringCast<UTF8CHAR, 256>(*LibraryDir).Get()), &Api, LoadError, sizeof(LoadError)))
	{
		UE_LOGF(LogDerivedDataBuildWorkerStreaming, Error, "Failed to load the zencompute-client library: %s", LoadError);
		return StreamingExitLoadFailed;
	}
	ON_SCOPE_EXIT { ZccUnloadApi(&Api); };

	// Announce the same build system and function versions that the -Version= pass reports, since
	// the runner only offers an action whose [Function, FunctionVersion, BuildSystemVersion] match.
	IBuild& BuildSystem = GetBuild();
	const FUtf8String WorkerName(FPlatformProcess::ExecutableName());
	const FUtf8String BuildSystemVersion(WriteToUtf8String<40>(BuildSystem.GetVersion()));
	TArray<FUtf8String> FunctionNames;
	TArray<FUtf8String> FunctionVersions;
	BuildSystem.GetFunctionRegistry().IterateFunctionVersions([&FunctionNames, &FunctionVersions](FUtf8StringView Name, const FGuid& Version)
	{
		FunctionNames.Emplace(Name);
		FunctionVersions.Emplace(WriteToUtf8String<40>(Version));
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
	if (Api.Connect(reinterpret_cast<const char*>(StringCast<UTF8CHAR, 256>(*Endpoint).Get()), &Worker, &Connection) != ZCC_OK)
	{
		UE_LOGF(LogDerivedDataBuildWorkerStreaming, Error, "Failed to connect to the compute runner: %s", Api.LastErrorMessage());
		return StreamingExitConnectFailed;
	}

	UE_LOGF(LogDerivedDataBuildWorkerStreaming, Display, "Serving %d build functions with up to %u concurrent actions.",
		Functions.Num(), MaxConcurrentActions);

	// One thread per concurrent action. Each runs its builds inline at blocking priority, so the
	// number of builds in progress is bounded by the concurrency announced to the runner.
	//
	// NOTE: A build function that also uses the worker thread pool, as a texture build does, adds its
	// tasks on top of these threads, and the pool already covers nearly every logical processor. A
	// worker with such functions can oversubscribe the machine even with a lower concurrency. This is
	// not addressed, because streaming mode has only been run with shader workers. Revisit it, for
	// example with a default concurrency per worker, if it shows up as a problem.
	//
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
	// Read the id before the cancellation watcher can see the action, because the watcher releases
	// the handle of a cancelled action, and from then on the handle is only valid with Action.Lock held.
	const FSharedString Name(WriteToString<64>(TEXT("ZenCompute/"), Api.ActionId(Handle)).ToView());

	FActiveAction Action;
	Action.Handle = Handle;
	{
		TUniqueLock Lock(ActiveActionsLock);
		ActiveActions.Add(&Action);
	}
	ON_SCOPE_EXIT
	{
		TUniqueLock Lock(ActiveActionsLock);
		ActiveActions.RemoveSingleSwap(&Action, EAllowShrinking::No);
	};

	FOptionalBuildAction BuildAction;
	FOptionalBuildInputs BuildInputs;
	{
		TUniqueLock Lock(Action.Lock);
		if (!Action.Handle)
		{
			return;
		}
		TUtf8StringBuilder<256> Error;
		if (!ReadAction(Action.Handle, Name, BuildAction, BuildInputs, Error))
		{
			UE_LOGF(LogDerivedDataBuildWorkerStreaming, Error, "Failed to read action '%ls': %s", *Name, *Error);
			Api.ActionComplete(Action.Handle, StreamingActionTransferFailed, reinterpret_cast<const char*>(*Error));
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

	TUtf8StringBuilder<256> Error;
	if (Output.IsNull())
	{
		Error << ANSITEXTVIEW("build completed without an output");
	}
	else if (WriteBuildOutput(Action.Handle, Output.Get(), Error))
	{
		Api.ActionComplete(Action.Handle, 0, nullptr);
		Action.Handle = nullptr;
		return;
	}

	UE_LOGF(LogDerivedDataBuildWorkerStreaming, Error, "Failed to complete action '%ls': %s", *Name, *Error);
	Api.ActionComplete(Action.Handle, StreamingActionTransferFailed, reinterpret_cast<const char*>(*Error));
	Action.Handle = nullptr;
}

bool FStreamingBuildWorker::ReadAction(
	ZccAction* Handle,
	const FSharedString& Name,
	FOptionalBuildAction& OutAction,
	FOptionalBuildInputs& OutInputs,
	FUtf8StringBuilderBase& OutError)
{
	// Rebuild the action from what the runner provides. The function and build system versions come
	// from the local registry, which the runner has already matched against the action's versions.
	IBuild& BuildSystem = GetBuild();
	const FUtf8SharedString Function(FUtf8StringView(Api.ActionFunction(Handle)));
	FBuildActionBuilder ActionBuilder = BuildSystem.CreateAction(Name, Function);
	FBuildInputsBuilder InputsBuilder = BuildSystem.CreateInputs(Name);

	// The parameters are the action's Constants object as a compact binary field with its type, which
	// may be uniform. Runners before zen d0f566eae also included the field name, which is accepted
	// too, as is an object without a field type.
	const void* ConstantsData = nullptr;
	uint64_t ConstantsSize = 0;
	if (Api.ActionParameters(Handle, &ConstantsData, &ConstantsSize) != ZCC_OK)
	{
		OutError << ANSITEXTVIEW("failed to get the action constants: ") << GetLastError();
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
			OutError << ANSITEXTVIEW("the action constants are not a valid compact binary object (") << ConstantsSize << ANSITEXTVIEW(" bytes, starting ");
			UE::String::BytesToHex(MakeArrayView(static_cast<const uint8*>(ConstantsData), int32(FMath::Min<uint64>(ConstantsSize, 16))), OutError);
			OutError << ANSITEXTVIEW(")");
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
		const FUtf8StringView Key = Api.ActionInputName(Handle, Index);
		const uint64 RawSize = Api.ActionInputSize(Handle, Index);

		ZccHash Hash;
		if (Api.ActionInputHash(Handle, Index, &Hash) != ZCC_OK)
		{
			OutError << ANSITEXTVIEW("failed to get the hash of input ") << Key << ANSITEXTVIEW(": ") << GetLastError();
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

bool FStreamingBuildWorker::ReadInput(ZccAction* Handle, uint32 Index, uint64 RawSize, FSharedBuffer& OutData, FUtf8StringBuilderBase& OutError)
{
	const FUtf8StringView Key = Api.ActionInputName(Handle, Index);

	// Inputs are copied into memory owned by the build rather than used in place, because releasing
	// a cancelled action, which can happen while its build is running, unmaps its mapped inputs.
	const void* MappedData = nullptr;
	uint64_t MappedSize = 0;
	if (Api.ActionMapInput(Handle, Index, &MappedData, &MappedSize) == ZCC_OK)
	{
		ON_SCOPE_EXIT { Api.ActionUnmapInput(Handle, Index); };
		if (MappedSize != RawSize)
		{
			OutError << ANSITEXTVIEW("input ") << Key << ANSITEXTVIEW(" is mapped with size ") << MappedSize << ANSITEXTVIEW(", expected ") << RawSize;
			return false;
		}
		OutData = FSharedBuffer::Clone(MappedData, MappedSize);
		return true;
	}

	// Inputs that the runner did not hand over as a file are streamed over the connection.
	ZccStream* Stream = nullptr;
	if (Api.ActionOpenInput(Handle, Index, &Stream) != ZCC_OK)
	{
		OutError << ANSITEXTVIEW("failed to open input ") << Key << ANSITEXTVIEW(": ") << GetLastError();
		return false;
	}
	ON_SCOPE_EXIT { Api.StreamClose(Stream); };

	FUniqueBuffer Data = FUniqueBuffer::Alloc(RawSize);
	uint64 Offset = 0;
	while (Offset < RawSize)
	{
		uint64_t BytesRead = 0;
		const ZccResult Result = Api.StreamRead(Stream, static_cast<uint8*>(Data.GetData()) + Offset, RawSize - Offset, &BytesRead);
		if (Result == ZCC_END_OF_STREAM)
		{
			break;
		}
		if (Result != ZCC_OK)
		{
			OutError << ANSITEXTVIEW("failed to read input ") << Key << ANSITEXTVIEW(": ") << GetLastError();
			return false;
		}
		Offset += BytesRead;
	}

	uint8 Extra = 0;
	uint64_t ExtraRead = 0;
	if (Offset != RawSize || Api.StreamRead(Stream, &Extra, 1, &ExtraRead) != ZCC_END_OF_STREAM)
	{
		OutError << ANSITEXTVIEW("input ") << Key << ANSITEXTVIEW(" does not have its declared size of ") << RawSize << ANSITEXTVIEW(" bytes");
		return false;
	}

	OutData = Data.MoveToShared();
	return true;
}

bool FStreamingBuildWorker::WriteBuildOutput(ZccAction* Handle, const FBuildOutput& Output, FUtf8StringBuilderBase& OutError)
{
	// The runner keys each output by the hash of its raw bytes, which is the raw hash that the build
	// output object records for the value, so the submitter can match them up.
	for (const FValueWithId& Value : Output.GetValues())
	{
		if (!Value.HasData())
		{
			continue;
		}
		if (!WriteCompressedOutput(Handle, *WriteToAnsiString<32>(Value.GetId()), Value.GetData(), OutError))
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

bool FStreamingBuildWorker::WriteCompressedOutput(ZccAction* Handle, const char* Name, const FCompressedBuffer& Data, FUtf8StringBuilderBase& OutError)
{
	// A value is compressed by the time its build completes. Hand it to the runner as it is, which
	// the runner then stores without compressing it again. The entry is null when the library that
	// the runner provides is older than version 2 of the API.
	if (Api.ActionWriteCompressedOutput)
	{
		const FSharedBuffer Compressed = Data.GetCompressed().ToShared();
		const ZccResult Result = Api.ActionWriteCompressedOutput(Handle, Name, Compressed.GetData(), Compressed.GetSize());
		if (Result == ZCC_OK)
		{
			return true;
		}
		if (Result != ZCC_ERROR_INVALID_ARGUMENT)
		{
			OutError << ANSITEXTVIEW("failed to write output ") << Name << ANSITEXTVIEW(": ") << GetLastError();
			return false;
		}
		// The library refused the buffer and left the connection as it was, so send the raw bytes.
		UE_LOGF(LogDerivedDataBuildWorkerStreaming, Warning, "Output %s was refused as a compressed buffer and is sent uncompressed: %s",
			Name, Api.LastErrorMessage());
	}

	// The runner compresses the raw bytes that it is sent.
	const FSharedBuffer RawData = Data.Decompress();
	if (RawData.GetSize() != Data.GetRawSize())
	{
		OutError << ANSITEXTVIEW("failed to decompress output ") << Name;
		return false;
	}
	return WriteOutput(Handle, Name, RawData.GetView(), OutError);
}

bool FStreamingBuildWorker::WriteOutput(ZccAction* Handle, const char* Name, FMemoryView Data, FUtf8StringBuilderBase& OutError)
{
	ZccStream* Stream = nullptr;
	if (Api.ActionOpenOutput(Handle, Name, &Stream) != ZCC_OK)
	{
		OutError << ANSITEXTVIEW("failed to open output ") << Name << ANSITEXTVIEW(": ") << GetLastError();
		return false;
	}

	// Every output must be closed before the action completes, including after a failed write.
	const ZccResult WriteResult = Data.IsEmpty() ? ZCC_OK : Api.StreamWrite(Stream, Data.GetData(), Data.GetSize());
	const ZccResult CloseResult = Api.StreamClose(Stream);
	if (WriteResult != ZCC_OK || CloseResult != ZCC_OK)
	{
		OutError << ANSITEXTVIEW("failed to write output ") << Name << ANSITEXTVIEW(": ") << GetLastError();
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
