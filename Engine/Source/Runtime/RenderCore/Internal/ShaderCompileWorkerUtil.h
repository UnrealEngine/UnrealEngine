// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ShaderCompilerCore.h"
#include "ShaderCompilerJobTypes.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Hash/xxhash.h"
#include "Memory/SharedBuffer.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FArchive;
template <typename FuncType> class TFunctionRef;

/**
 * Every externalized shared input blob begins with this header so the worker can verify it was served the right,
 * complete file for a virtual path before deserializing it; a mismatch pinpoints a virtual file transport or
 * registration bug instead of surfacing as garbage deserialization.
 */
struct FExternalizedSharedInputHeader
{
	static constexpr uint32 EnvironmentMagic = 0x55454E56;        // 'UENV'
	static constexpr uint32 ParameterStructureMagic = 0x55535452; // 'USTR'
	static constexpr uint32 VersionMapMagic = 0x55564552;         // 'UVER'

	uint32 Magic = 0;
	uint64 PayloadSize = 0;
	uint64 PayloadHash = 0;

	static constexpr int64 SerializedSize = sizeof(uint32) + sizeof(uint64) + sizeof(uint64);

	friend FArchive& operator<<(FArchive& Ar, FExternalizedSharedInputHeader& Header)
	{
		return Ar << Header.Magic << Header.PayloadSize << Header.PayloadHash;
	}
};

/** Writes a placeholder header; FinalizeExternalizedSharedInput fills it in once the payload has been serialized after it. */
inline void BeginExternalizedSharedInput(FMemoryWriter& Ar, uint32 Magic)
{
	FExternalizedSharedInputHeader Header;
	Header.Magic = Magic;
	Ar << Header;
}

inline void FinalizeExternalizedSharedInput(FMemoryWriter& Ar, TArray<uint8>& Bytes, uint32 Magic)
{
	FExternalizedSharedInputHeader Header;
	Header.Magic = Magic;
	Header.PayloadSize = uint64(Bytes.Num()) - FExternalizedSharedInputHeader::SerializedSize;
	Header.PayloadHash = FXxHash64::HashBuffer(Bytes.GetData() + FExternalizedSharedInputHeader::SerializedSize, Header.PayloadSize).Hash;
	const int64 EndPos = Ar.Tell();
	Ar.Seek(0);
	Ar << Header;
	Ar.Seek(EndPos);
}

/**
 * A shared compile input externalized by WriteTasks into its own blob, to be registered by the distributed build
 * controller as a virtual file so every job can reference it by path instead of carrying the data inline.
 */
struct FExternalizedSharedInput
{
	/** Full virtual path the worker loads the file from; session-stable and never reused for different contents. */
	FString VirtualPath;

	/** Serialized file contents. */
	FSharedBuffer Bytes;

	/** True for inputs that live for the whole session (a bounded set); false for inputs refcounted by in-flight tasks. */
	bool bSessionPersistent = false;
};

/**
 * Dispatch-thread state persisting across WriteTasks calls when shared inputs are externalized, so session-persistent
 * blobs are serialized and emitted only once instead of once per task.
 */
struct FExternalizedSharedInputCache
{
	/** Root directory for shared input virtual paths, from IDistributedBuildController::GetSharedInputVirtualFileRoot. */
	FString RootPath;

	/** Session-persistent virtual paths whose bytes were already emitted with an earlier task. */
	TSet<FString> EmittedPersistentPaths;

	/** Virtual paths assigned to parameter structures; the path is content-addressed (a hash of the structure's serialized bytes), as type names are not unique. */
	TMap<const FShaderParametersMetadata*, FString> ParameterStructurePaths;

	/**
	 * Creates the release handle attached to a shared environment when it is first externalized; the handle is
	 * destroyed with the environment, telling the controller to delete the environment's virtual file. Set by
	 * the dispatch thread when the controller manages shared input files.
	 */
	TFunction<TSharedPtr<void>(const FString& VirtualPath)> CreateEnvironmentReleaseHandle;
};

/**
 * Leads every message of the compile error remapping exchange, so a reader handed an unexpected payload rejects it
 * up front instead of allocating from garbage lengths behind it.
 */
inline constexpr uint32 ShaderErrorRemapMagic = 'SREM';

/**
 * Ceiling on either message of the exchange. A distributed build controller routes these through a fixed 64KB
 * buffer, so this claims nearly all of it and leaves the same 4KB the transport itself reserves for framing.
 * The worker must have room for a whole response: the transport copies the reply into the worker's buffer
 * without checking its capacity in shipping builds.
 */
inline constexpr int32 MaxShaderErrorRemapMessageSize = 60 * 1024;

/**
 * A worker's request for the original source locations of a failed job's errors. Workers compile stripped
 * preprocessed source, so their diagnostics name the filename sentinel and a stripped line number, and the data
 * mapping those back to real files is held only by the host's copy of the job.
 */
struct FShaderErrorRemapRequest
{
	/** Input hash of the single job that produced the errors; the host matches it against its in-flight jobs. */
	FShaderCompilerInputHash JobInputHash;

	/** True when the errors came from the job's secondary output, which was preprocessed and stripped separately. */
	bool bSecondaryOutput = false;

	TArray<FShaderCompilerError> Errors;

	/**
	 * Serializes the request, dropping trailing errors until it fits the message ceiling and leaving Errors
	 * truncated to what was written so it still lines up with the response. Returns false if not even one error
	 * fits, in which case nothing should be sent.
	 */
	RENDERCORE_API bool Write(TArray<uint8>& OutBytes);

	/** Returns false for a payload that is not a request or that is truncated. */
	RENDERCORE_API bool Read(FArchive& Ar);
};

/** Display strings for the errors of the corresponding request, in the same order, naming original source locations. */
struct FShaderErrorRemapResponse
{
	TArray<FString> ErrorStrings;

	/**
	 * Serializes the response, dropping trailing strings until it fits MaxSize. Remapping expands the text it
	 * rewrites, replacing the filename sentinel with a real source path, so a response can overrun the ceiling
	 * where the request it answers did not. Dropping from the end keeps the strings that remain aligned with
	 * the request, leaving the worker to report only as many errors as came back.
	 */
	RENDERCORE_API bool Write(TArray<uint8>& OutBytes, int32 MaxSize);

	/** Returns false for a payload that is not a response or that is truncated. */
	RENDERCORE_API bool Read(FArchive& Ar);
};

struct FSCWErrorCode
{
	enum ECode : int32
	{
		NotSet = -1,
		Success,
		GeneralCrash,
		BadVersion,
		BadInputVersion,
		BadSingleJobHeader,
		BadPipelineJobHeader,
		CantDeleteInputFile,
		CantSaveOutputFile,
		NoTargetShaderFormatsFound,
		CantCompileForSpecificFormat,
		CrashInsidePlatformCompiler,
		BadInputFile,
		MissingVirtualInputFile,
		OutOfMemory,
	};

private:
	struct FState
	{
		ECode Code = NotSet;
		FString Info;
	};

public:
	/**
	 * Gives the thread that constructs it an error code of its own, which starts as NotSet, until it is destroyed.
	 *
	 * Every function below acts on the error code of the innermost scope on the calling thread, or on the error code
	 * of the process when the calling thread has no scope. A scope therefore only captures what is reported on the
	 * thread that constructed it. A report from any other thread, including a task launched from inside the scope,
	 * goes to that thread's own scope or to the process.
	 *
	 * A scope must be destroyed on the thread that constructed it, and scopes on one thread in reverse order of
	 * construction.
	 */
	class FScope
	{
	public:
		RENDERCORE_API FScope();
		RENDERCORE_API ~FScope();
		FScope(const FScope&) = delete;
		FScope& operator=(const FScope&) = delete;

	private:
		friend struct FSCWErrorCode;
		FScope* Previous;
		FState State;
	};

	/** Sets the error code and its information string, replacing any that were set. See FScope for which error code this is. */
	static RENDERCORE_API void Report(ECode Code, const FStringView& Info = {});

	/** Resets the error code to NotSet and empties its information string. See FScope for which error code this is. */
	static RENDERCORE_API void Reset();

	/** Returns the error code, which is NotSet if nothing was reported. See FScope for which error code this is. */
	static RENDERCORE_API ECode Get();

	/** Returns the information string of the error code, which is empty if none was reported. See FScope for which error code this is. */
	static RENDERCORE_API const FString& GetInfo();

	/** Returns true if an error code has been reported. Equivalent to 'Get() != NotSet'. */
	static RENDERCORE_API bool IsSet();

private:
	static FState& GetActiveState();

	static FState ProcessState;
};

class FShaderCompileWorkerUtil
{
public:
	enum class EWriteTasksFlags : uint8
	{
		None = 0,
		CompressTaskFile = 1 << 0,
		SkipSource = 1 << 1,
		// Emit shared inputs (format version map, shared environments, parameter structures) as externalized blobs
		// referenced by virtual path instead of inlining them in the task file. Requires passing SharedInputCache and
		// OutSharedInputs to WriteTasks, and a controller that registers the blobs as virtual files.
		ExternalizeSharedInputs = 1 << 2,
	};

	enum class EReadTasksFlags : uint8
	{
		None = 0,
		WillRetry = 1 << 0,
	};

	RENDERCORE_API static void LogQueuedCompileJobs(const TArray<FShaderCommonCompileJobPtr>& QueuedJobs, int32 NumProcessedJobs);
	RENDERCORE_API static void DumpDebugCompileInput(FShaderCommonCompileJob& Job, FShaderDebugDataContext& Ctx);
	RENDERCORE_API static bool WriteTasks(TConstArrayView<FShaderCommonCompileJobPtr> QueuedJobs, FArchive& TransferFile, EWriteTasksFlags Flags = EWriteTasksFlags::None, TArray<FMemoryView>* OutCompressedSource = nullptr, FExternalizedSharedInputCache* SharedInputCache = nullptr, TArray<FExternalizedSharedInput>* OutSharedInputs = nullptr);
	RENDERCORE_API static FSCWErrorCode::ECode ReadTasks(const TArray<FShaderCommonCompileJobPtr>& QueuedJobs, FArchive& OutputFile, FShaderCompileWorkerDiagnostics* OutWorkerDiagnostics, EReadTasksFlags Flags = EReadTasksFlags::None);

	/**
	 * Absolute path of the ShaderCompileWorker executable to launch: the engine's, the project-specific build if one exists and
	 * this process runs native code from the project directory, or the one in the launch directory when
	 * -UseShaderCompilerFromLaunchDir is on the command line.
	 *
	 * The choice is made on the first call and kept for the process. That call reads the project's and the plugins' descriptors,
	 * so it belongs on the game thread; FShaderCompileJobManager makes it when it is created.
	 */
	RENDERCORE_API static FString GetWorkerExecutablePath();

#if WITH_EDITORONLY_DATA
	[[nodiscard]] RENDERCORE_API static const TArray<const IShaderFormat*>& GetShaderFormats();

	RENDERCORE_API static void ProcessInputFromArchive(
		FArchive* InputFilePtr,
		const FString& DumpDebugInfoPathOverride,
		TConstArrayView<FString> DebugSourceFiles,
		TFunctionRef<TArray<uint8> (int32)> LoadVirtualSourceFile,
		TFunctionRef<TArray<uint8> (const FString&)> LoadSharedInputFile,
		int32& OutNumProcessedJobs,
		TArray<FShaderCompileJob>& OutSingleJobs,
		TArray<FShaderPipelineCompileJob>& OutPipelineJobs,
		TArray<FString>& OutPipelineNames);

	RENDERCORE_API static void WriteToOutputArchive(
		FArchive& OutputFile,
		const FString& HostName,
		FShaderCompileWorkerDiagnostics& WorkerDiagnostics,
		int32 NumProcessedJobs,
		TArray<FShaderCompileJob>& SingleJobs,
		TArray<FShaderPipelineCompileJob>& PipelineJobs,
		TArray<FString>& PipelineNames);

	RENDERCORE_API static int64 WriteOutputFileHeader(
		FArchive& OutputFile,
		const FString& HostName,
		FShaderCompileWorkerDiagnostics& WorkerDiagnostics,
		int32 NumProcessedJobs,
		int32 CallstackLength,
		const TCHAR* Callstack,
		int32 ExceptionInfoLength,
		const TCHAR* ExceptionInfo);

	RENDERCORE_API static void UpdateFileSize(FArchive& OutputFile, int64 FileSizePosition);
#endif // WITH_EDITORONLY_DATA

private:
	static bool HandleWorkerCrash(
		const TArray<FShaderCommonCompileJobPtr>& QueuedJobs,
		FArchive& OutputFile,
		int32 OutputVersion,
		int64 FileSize,
		FSCWErrorCode::ECode ErrorCode,
		int32 NumProcessedJobs,
		int32 CallstackLength,
		int32 ExceptionInfoLength,
		int32 HostnameLength,
		bool bWillRetry);
};

ENUM_CLASS_FLAGS(FShaderCompileWorkerUtil::EWriteTasksFlags);
ENUM_CLASS_FLAGS(FShaderCompileWorkerUtil::EReadTasksFlags);
