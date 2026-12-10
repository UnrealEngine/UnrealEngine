// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetRegistry/PackageReader.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Experimental/UnifiedError/UnifiedError.h"
#include "Misc/Optional.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Templates/UnrealTemplate.h"
#include "Templates/ValueOrError.h"

namespace UE::PackageTool
{

// Which filesystem operation a FileIOError describes. Carried as a field on the single shared IO error so
// the file/directory failures don't each need their own error declaration. The value renders into the
// message as the verb phrase following "Failed to" (see LexToString / SerializeForLog below).
// This can be removed when the underlying APIs used return their own FError
enum class EFileOperation : uint8
{
	OpenForRead,   // open an existing file for reading
	Read,          // read or deserialize an already-opened input file
	OpenForWrite,  // create or open a file for writing
	Write,         // write to an already-opened output file
	MakeDirectory, // create a directory to write output into (CreateDirectory clashes with a Win32 macro)
};

inline const TCHAR* LexToString(EFileOperation Operation)
{
	switch (Operation)
	{
	case EFileOperation::OpenForRead:     return TEXT("open input file");
	case EFileOperation::Read:            return TEXT("read input file");
	case EFileOperation::OpenForWrite:    return TEXT("open output file");
	case EFileOperation::Write:           return TEXT("write output file");
	case EFileOperation::MakeDirectory:   return TEXT("create output directory");
	default:                              return TEXT("access");
	}
}

// Lets EFileOperation be used as an error field: the message substitutes its verb phrase.
inline void SerializeForLog(FCbWriter& Writer, EFileOperation Operation)
{
	Writer.AddString(LexToString(Operation));
}

} // namespace UE::PackageTool

// Lets FPackageReader::EOpenPackageResult be used as an error field (and logged directly via UE_LOGFMT)
// so FailedToOpenPackage keeps the typed result rather than flattening it to an int/string at the call
// site. Lives in the global namespace because that is the enum's associated namespace for ADL.
inline void SerializeForLog(FCbWriter& Writer, FPackageReader::EOpenPackageResult Result)
{
	Writer.AddString(LexToString(Result));
}

UE_DECLARE_ERROR_MODULE(UE_EMPTY, UE::PackageTool::Errors)

// A file or directory operation failed. Operation identifies which one; Path is the file/directory it was
// attempted on. The Operation field distinguishes which file operation failed.
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 1, FileIOError,
	"Failed to {Operation} {Path}", (UE::PackageTool::EFileOperation, Operation), (FString, Path))

// Failed to open a package file. Result carries the package reader's typed open result.
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 2, FailedToOpenPackage,
	"Failed to open package {Path}: {Result}",
	(FString, Path), (FPackageReader::EOpenPackageResult, Result))

// Failed to read one section (name table, imports, asset registry data, ...) of an opened package.
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 3, FailedToReadPackageSection,
	"Failed to read {Section} from package {Path}", (FString, Path), (FString, Section))

// Failed to load a saved asset registry state (.bin) from disk.
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 4, FailedToLoadAssetRegistry,
	"Failed to load asset registry state from {Path}", (FString, Path))

// Failed to open the SQLite database. DatabaseError carries FSQLiteDatabase::GetLastError().
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 5, FailedToOpenDatabase,
	"Failed to open database {Path}: {DatabaseError}", (FString, Path), (FString, DatabaseError))

// Failed to compile a SQLite prepared statement. DatabaseError carries FSQLiteDatabase::GetLastError().
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 6, FailedToCreatePreparedStatement,
	"Failed to create prepared statement: {DatabaseError} (statement: {Statement})",
	(FString, Statement), (FString, DatabaseError))

// Failed to execute a SQLite prepared statement. DatabaseError carries FSQLiteDatabase::GetLastError().
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 7, FailedToExecuteStatement,
	"Failed to execute prepared statement: {DatabaseError}", (FString, DatabaseError))

// An input path passed for scanning is neither an existing file nor an existing directory.
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 8, InputPathNotFound,
	"Input path {Path} is neither a file nor a directory", (FString, Path))

// A scanned package has a licensee version set (the condition LicenseeVersionIsError checks for).
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 9, PackageHasLicenseeVersion,
	"Package {Path} has a licensee version set", (FString, Path))

// A regular file occupies the path requested as an output directory, so the directory cannot be created.
UE_DECLARE_ERROR(UE_EMPTY, UE::PackageTool::Errors, 10, OutputPathIsFile,
	"Output directory path {Path} is occupied by a file", (FString, Path))

namespace UE::PackageTool
{

using FError = UE::UnifiedError::FError;

// Result of a fallible operation that produces a value of type T, or an FError.
template <typename T>
using TResult = TValueOrError<T, FError>;

// Result of a fallible operation that produces no value, or an FError.
using FResult = TValueOrError<void, FError>;

// Records the first error produced during a run.
//
// CLI11 invokes subcommand callbacks through a void std::function, so a subcommand body cannot return an
// FError directly. Instead the body returns FResult and its callback hands any error here; the main loop
// reports it after parsing and uses its code for the process exit code. Only the first error is kept.
void RecordError(FError Error);

// Takes the recorded error (if any), clearing it. Called once by the main loop after parsing.
TOptional<FError> ConsumePendingError();

// Adapts a subcommand body returning FResult into the void callback CLI11 expects, routing any error to
// RecordError. Usage: App->final_callback(WrapResult([this]{ return Main(); }));
template <typename BodyType>
auto WrapResult(BodyType&& Body)
{
	return [Body = Forward<BodyType>(Body)]()
	{
		FResult Result = Body();
		if (Result.HasError())
		{
			RecordError(Result.StealError());
		}
	};
}

} // namespace UE::PackageTool
