// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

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
	static constexpr uint32 FormatVersionMapMagic = 0x55464D54;   // 'UFMT'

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

struct FSCWErrorCode
{
	enum ECode : int32
	{
		NotSet = -1,
		Success,
		GeneralCrash,
		BadShaderFormatVersion,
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

	/**
	Sets the global SCW error code if it hasn't been set before.
	Call Reset first before setting a new value.
	Returns true on success, otherwise the error code has already been set.
	*/
	static RENDERCORE_API void Report(ECode Code, const FStringView& Info = {});

	/** Resets the global SCW error code to NotSet. */
	static RENDERCORE_API void Reset();

	/** Returns the global SCW error code. */
	static RENDERCORE_API ECode Get();

	/** Returns the global SCW error code information string. Empty string if not set. */
	static RENDERCORE_API const FString& GetInfo();

	/** Returns true if the SCW global error code has been set. Equivalent to 'Get() != NotSet'. */
	static RENDERCORE_API bool IsSet();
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
	 * Absolute path of the ShaderCompileWorker executable to launch: the project-specific build if one exists, otherwise the
	 * engine's, or the one in the launch directory when DevOptions.Shaders bUseShaderCompilerFromLaunchDir is set.
	 */
	RENDERCORE_API static FString GetWorkerExecutablePath();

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
