// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/AnsiString.h"
#include "Containers/Array.h"
#include "Containers/SharedString.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Memory/MemoryView.h"
#include "Memory/SharedBuffer.h"
#include "Misc/NotNull.h"
#include "Misc/StringBuilder.h"
#include "Serialization/CompactBinary.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class FArchive;
class FShaderCompileJob;
class FShaderParametersMetadata;
class FShaderPipelineCompileJob;
struct FShaderCompilerEnvironment;

/**
 * Schema of the Compile<Format>Shader derived data build functions, shared by the host and the functions.
 * Uses only Core types to avoid a dependency on DerivedDataCache.
 *
 * Constants (one object under ConstantsKey):
 *   Format        string   shader format name, for routing and logs
 *   Frequency     uint32   shader frequency, for logs
 *   ShaderName    string   for logs
 *   FormatVersion uint32   IShaderFormat::GetVersion(Format) on the host
 *   InputVersion  int32    ShaderCompileWorkerInputVersion on the host
 *   Data          binary   FShaderCompileJob::SerializeWorkerInputNoSource
 *
 * Inputs:
 *   Source           the compressed FShaderSource of the job
 *   SecondarySource  the compressed FShaderSource of the secondary compile, if the job has one
 *   SharedEnvironment  optional, FSharedShaderCompilerEnvironment::GetSerializedCompilationDependencies, header included
 *   ParameterStructures  optional, WriteParameterStructures of the root parameter structure
 *
 * Values:
 *   Output  FShaderCompileJob::SerializeWorkerOutput, which includes the secondary output and bSucceeded.
 *           The compile time in it is always zero, because a value must depend only on the inputs of the build.
 *
 * Meta:
 *   CompileTime  float  seconds taken to compile, which the host restores into the output of the job
 *
 * A pipeline compiles its stages together and has one object under ConstantsKey:
 *   PipelineName   string   for logs
 *   Stages         array    one object per stage, in the format of the constants above
 *
 * The inputs, values, and meta of a pipeline are those above for each stage, with keys from MakeStageKey: Source0,
 * SharedEnvironment0, Output0, CompileTime0, Source1, ... Stages that share an environment or parameter structures
 * reference the same input data. The pipeline succeeded if every stage succeeded.
 */
namespace UE::ShaderBuild
{

RENDERCORE_API void WriteParameterStructure(FArchive& Ar, TNotNull<const FShaderParametersMetadata*> Struct,
	TFunctionRef<void (FArchive&, const FShaderParametersMetadata*)> WriteStructReference);

#if WITH_EDITORONLY_DATA

/**
 * Reads one parameter structure. Strings are allocated in the arrays, which must outlive the structure.
 * Returns null if the archive is in error after reading, which ReadStructReference must cause when it fails to resolve a reference.
 */
[[nodiscard]] RENDERCORE_API TUniquePtr<FShaderParametersMetadata> ReadParameterStructure(
	FArchive& Ar,
	TArray<TUniquePtr<FString>>& AllocatedStrings,
	TArray<TUniquePtr<FAnsiString>>& AllocatedAnsiStrings,
	TFunctionRef<const FShaderParametersMetadata* (FArchive&)> ReadStructReference);

/** Checks the size, magic, and hash of a shared input. Its payload begins at FExternalizedSharedInputHeader::SerializedSize. */
[[nodiscard]] RENDERCORE_API bool ValidateExternalizedSharedInput(FMemoryView Blob, uint32 ExpectedMagic, FStringView Name, FString& OutError);

inline constexpr FAnsiStringView ConstantsKey = ANSITEXTVIEW("Input");
inline constexpr FAnsiStringView SourceKey = ANSITEXTVIEW("Source");
inline constexpr FAnsiStringView SecondarySourceKey = ANSITEXTVIEW("SecondarySource");
inline constexpr FAnsiStringView SharedEnvironmentKey = ANSITEXTVIEW("SharedEnvironment");
inline constexpr FAnsiStringView ParameterStructuresKey = ANSITEXTVIEW("ParameterStructures");
inline constexpr FAnsiStringView OutputKey = ANSITEXTVIEW("Output");
inline constexpr FAnsiStringView CompileTimeKey = ANSITEXTVIEW("CompileTime");

enum class EShaderBuildFunction : uint8
{
	Shader,
	Pipeline,
};

/**
 * Returns the name of the build function that compiles shaders or shader pipelines of a format:
 * Compile<F>Shader or Compile<F>ShaderPipeline, where <F> is the format name with non-alphanumerics removed.
 */
[[nodiscard]] RENDERCORE_API FUtf8SharedString MakeShaderBuildFunctionName(FName Format, EShaderBuildFunction Kind);

/** Key of an input or value of one stage of a pipeline. */
inline auto MakeStageKey(FAnsiStringView Key, int32 StageIndex)
{
	return WriteToUtf8String<32>(Key, StageIndex);
}

[[nodiscard]] RENDERCORE_API FCbObject WriteConstants(FShaderCompileJob& Job, uint32 FormatVersion);
[[nodiscard]] RENDERCORE_API bool ReadConstants(FCbObjectView Constants, FShaderCompileJob& OutJob, uint32& OutFormatVersion, FString& OutError);

[[nodiscard]] RENDERCORE_API FCbObject WritePipelineConstants(FShaderPipelineCompileJob& Job, uint32 FormatVersion);
[[nodiscard]] RENDERCORE_API TUniquePtr<FShaderPipelineCompileJob> ReadPipelineConstants(FCbObjectView Constants, FString& OutPipelineName, uint32& OutFormatVersion, FString& OutError);

[[nodiscard]] RENDERCORE_API FSharedBuffer WriteOutput(FShaderCompileJob& Job);
[[nodiscard]] RENDERCORE_API bool ReadOutput(FMemoryView Output, FShaderCompileJob& Job, FString& OutError);

[[nodiscard]] RENDERCORE_API bool ReadSharedEnvironment(FMemoryView Blob, FShaderCompilerEnvironment& Out, FString& OutError);

[[nodiscard]] RENDERCORE_API FSharedBuffer WriteParameterStructures(const FShaderParametersMetadata& Root);

/** A closure of parameter structures and the storage for their strings. */
class FParameterStructures
{
public:
	[[nodiscard]] const FShaderParametersMetadata* GetRoot() const { return Structures.IsEmpty() ? nullptr : Structures.Last().Get(); }

	[[nodiscard]] RENDERCORE_API static TSharedPtr<const FParameterStructures> Read(FMemoryView Blob, FString& OutError);

private:
	// Strings are referenced by raw pointer from the structures, which are destroyed first.
	TArray<TUniquePtr<FString>> Strings;
	TArray<TUniquePtr<FAnsiString>> AnsiStrings;
	TArray<TUniquePtr<FShaderParametersMetadata>> Structures;
};

#endif // WITH_EDITORONLY_DATA

} // UE::ShaderBuild
