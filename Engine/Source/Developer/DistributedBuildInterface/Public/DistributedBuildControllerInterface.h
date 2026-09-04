// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Memory/MemoryView.h"
#include "Memory/SharedBuffer.h"
#include "Modules/ModuleInterface.h"
#include "Features/IModularFeatures.h"
#include "Async/Async.h"
#include "Templates/Function.h"

// Context passed to an optional custom output validator. OutputData may be empty when the
// controller writes the result directly to OutputFileName instead of returning virtual file data.
// Holds references to caller-owned data, so it must not outlive the validator call.
struct FOutputDataValidationContext
{
	FOutputDataValidationContext(TArrayView<const uint8> InOutputData, const FString& InOutputFileName, uint32 InExitCode)
		: OutputData(InOutputData)
		, OutputFileName(InOutputFileName)
		, ExitCode(InExitCode)
	{
	}

	TArrayView<const uint8> OutputData;
	const FString& OutputFileName;
	uint32 ExitCode;
};

// Optional custom output data validator. When set on FTaskCommandData, this callback is
// invoked by HandleUbaJobFinished instead of the default format and size check. Return true
// if the output is semantically valid for the producing task type.
using FOutputDataValidator = TFunction<bool(const FOutputDataValidationContext& Context)>;

// Handler invoked on the host when a running task sends a message back through the controller's transport. The
// contents are opaque to the controller. Returns the number of bytes written into Response, or 0 when the message
// could not be handled, in which case the task carries on without a reply.
using FTaskMessageHandler = TFunction<int32(TConstArrayView<uint8> Request, TArrayView<uint8> Response)>;

struct FDistributedBuildTaskResult
{
	int32 ReturnCode;
	bool bCompleted;
	// If the distributed controller supports virtual files, the output file data will be populated here instead of being written to a file on disk
	TArray<uint8> OutputData;
};

struct FDistributedBuildStats
{
	uint32 MaxRemoteAgents = 0;
	uint32 MaxActiveAgentCores = 0;
};

// A shared compile input carried alongside a task, to be registered by the controller as a virtual file under its
// shared input root (see IDistributedBuildController::GetSharedInputVirtualFileRoot). Paths are session-stable and
// never reused for different contents, so the controller can deduplicate registrations across tasks by path.
struct FSharedInputDescriptor
{
	// Full virtual path the remote worker loads the file from.
	FString VirtualPath;

	// File contents. Null when a previous task already carried the bytes for this path, in which case the
	// controller is expected to still have the file registered.
	FSharedBuffer Bytes;

	// True for inputs that live for the whole session (a bounded set, registered once and kept). False for inputs
	// whose registration is tied to the lifetime of the object owning their contents: the controller keeps the file
	// registered until the release handle created for the path is destroyed (see CreateSharedInputReleaseHandle).
	bool bSessionPersistent = false;
};

struct FTaskCommandData
{
	FString Command;
	FString WorkingDirectory;
	FString InputFileName;
	FString OutputFileName;
	// Command-line arguments for the remote task. Positional args first (consumed
	// by index), flags after. Controllers must APPEND their own flags, never
	// prepend, to keep the positional prefix intact.
	FString ExtraCommandArgs;
	FString Description; 									// Optional string describing the task; can be used by the controller implementation for debug purposes (i.e. UBA breadcrumbs, or the display name when a single line)
	uint32 DispatcherPID = 0;
	TArray<uint8> InputFileData; 							// Optional byte array containing the contents of the input file; only used if the controller supports virtual files
	TArray <FMemoryView> SourceData; 						// Optional array of memory views containing the compressed source files; only used if the controller supports virtual files
	TSharedPtr<void, ESPMode::ThreadSafe> SourceDataOwner;	// Optional shared pointer to opaque data keeping the memory referenced by SourceData alive
	TArray<FSharedInputDescriptor> SharedInputs;			// Optional externalized shared inputs referenced by this task; only used if the controller provides a shared input virtual file root
	TArray<FString> AdditionalOutputFolders; 				// Optional additional folder(s) which task may write artifacts to
	FOutputDataValidator OutputValidator;					// Optional custom output data validator. If set, HandleUbaJobFinished calls this instead of the default format and size check.
};

struct FDistributedBuildTask
{
	uint32 ID;
	FTaskCommandData CommandData;
	TPromise<FDistributedBuildTaskResult> Promise;

	FDistributedBuildTask(uint32 ID, const FTaskCommandData& CommandData, TPromise<FDistributedBuildTaskResult>&& Promise)
		: ID(ID)
		, CommandData(CommandData)
		, Promise(MoveTemp(Promise))
	{
	}

	/** Sets the promised task result to being incomplete, i.e. FDistributedBuildTaskResult::bCompleted=false. */
	void Cancel()
	{
		FDistributedBuildTaskResult Result;
		Result.ReturnCode = 0;
		Result.bCompleted = false;
		Promise.SetValue(Result);
	}

	/** Sets the promised task result to being completed with the specified return code. */
	void Finalize(int32 InReturnCode, TArray<uint8>&& OutputData = {})
	{
		FDistributedBuildTaskResult Result;
		Result.ReturnCode = InReturnCode;
		Result.bCompleted = true;
		Result.OutputData = MoveTemp(OutputData);
		Promise.SetValue(Result);
	}
};

struct FTaskResponse
{
	uint32 ID;
	int32 ReturnCode;
};

class IDistributedBuildController : public IModuleInterface, public IModularFeature
{
public:
	virtual bool SupportsDynamicReloading() override { return false; }

	// Returns true if this distributed controller also supports local workers alongside remote workers. By default false.
	virtual bool SupportsLocalWorkers() { return false; }
	
	virtual bool RequiresRelativePaths() { return false; }

	// Override to return true if this distributed controller supports file virtualization; by doing so the distributed compilation thread will skip writing input files to disk
	// and instead populate FTaskCommandData::InputFileData and FTaskCommandData::SourceData, as well as reading results from memory instead of a file on disk
	virtual bool SupportsVirtualFiles() const { return false; }

	// Override to return the root directory under which session-stable shared input virtual files are created. A non-empty
	// root (only meaningful alongside SupportsVirtualFiles) opts in to externalized shared inputs: task dispatch populates
	// FTaskCommandData::SharedInputs with blobs the controller must register as virtual files, deduplicated by path, and
	// each job references them by path instead of carrying the shared data inline in the input file.
	virtual FString GetSharedInputVirtualFileRoot() const { return FString(); }

	// Override to return false to request that each compile job be dispatched as its own task. Only sensible when shared
	// inputs are externalized via virtual files (see GetSharedInputVirtualFileRoot), which removes the data-amortization
	// benefit batching exists for.
	virtual bool IsJobBatchingEnabled() const { return true; }

	// Creates an opaque handle tying a shared input virtual file's registration to the lifetime of the object owning
	// its contents: dispatch attaches the handle to that object, and once the last reference is released the
	// controller deletes the virtual file. A path whose handle was released is never registered again. Returns null
	// if the controller does not manage shared input virtual files.
	virtual TSharedPtr<void> CreateSharedInputReleaseHandle(const FString& VirtualPath) { return nullptr; }

	// Sets the maxmium number of local workers. Ignored if this controller does not support local workers.
	virtual void SetMaxLocalWorkers(int32 InMaxNumLocalWorkers) { /*dummy*/ }

	// Registers a folder holding task outputs which no other task ever reads back, letting a controller skip whatever
	// bookkeeping it does to make outputs visible to subsequent tasks. Must be called before InitializeController, and
	// is ignored by controllers which have no such bookkeeping.
	virtual void AddTransientOutputFolder(const FString& InFolder) { /*dummy*/ }

	// Registers the handler for messages sent by tasks while they run, letting a task ask the dispatcher for
	// something only the host knows. Ignored by controllers with no back-channel to a running task, whose tasks
	// then never receive a reply.
	virtual void SetTaskMessageHandler(FTaskMessageHandler Handler) { /*dummy*/ }

	virtual void InitializeController() = 0;
	
	// Returns true if the controller may be used.
	virtual bool IsSupported() = 0;

	// Returns the name of the controller. Used for logging purposes.
	virtual const FString GetName() = 0;

	virtual FString RemapPath(const FString& SourcePath) const { return SourcePath; }

	virtual void Tick(float DeltaSeconds){}

	// Returns a new file path to be used for writing input data to.
	virtual FString CreateUniqueFilePath() = 0;

	// Returns the distributed build statistics since the last call and resets its internal values. Returns false if there are no statistics provided.
	virtual bool PollStats(FDistributedBuildStats& OutStats) { return false; }

	// Launches a task. Returns a future which can be waited on for the results.
	virtual TFuture<FDistributedBuildTaskResult> EnqueueTask(const FTaskCommandData& CommandData) = 0;
	
	static const FName& GetModularFeatureType()
	{
		static FName FeatureTypeName = FName(TEXT("DistributedBuildController"));
		return FeatureTypeName;
	}
};
