// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JsonObjectGraph/Stringify.h"
#include "JsonObjectGraph/NativeLayout.h"
#include "DataTableLayouts.h"
#include "Dom/JsonObject.h"
#include "EdGraphPinLayouts.h"
#include "IO/IoDispatcher.h"
#include "Logging/LogSuppressionInterface.h"
#include "Logging/StructuredLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Modules/ModuleManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "UObject/Class.h"
#include "UObject/GCObject.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/LinkerLoad.h"
#include "UObject/Package.h"

#include "OnDiskOverrides.h"
#include "OutputDeviceStderr.h"


#include <stdio.h>

#if PLATFORM_WINDOWS
#include <io.h>
#include <fcntl.h>
#endif

#include "MainLoopSteps.inl" // AddProgramSteps and the step tables it adds

DEFINE_LOG_CATEGORY_STATIC(LogUnrealAssetStringify, Log, All);

// These macros are not defined by UBT for an Engine program with bTreatAsEngineModule=true.
#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
IMPLEMENT_PROGRAM_MODULE(UnrealAssetStringify, "UnrealAssetStringify");

// Write the stringified JSON to stdout. stdout is reserved exclusively for this
// structured output; all engine log/diagnostic output goes to stderr (see the
// FStderrOutput device installed in main and bAllowEngineStdioOutput=false in
// the .Target.cs). The std streams are put into binary mode in main, so these
// UTF-8 bytes are emitted byte-for-byte on every platform.
static void WriteJsonToStdout(const FUtf8String& Json)
{
	const TArray<UTF8CHAR>& CharArray = Json.GetCharArray();
	if(CharArray.Num() > 1) // Num() includes the null terminator
	{
		fwrite(CharArray.GetData(), sizeof(UTF8CHAR), CharArray.Num() - 1, stdout);
	}
	// Newline for terminal hygiene:
	fputc('\n', stdout);
	fflush(stdout);

#if !UE_BUILD_SHIPPING
	// Debugger convenience: the VS Output window is the OutputDebugString channel,
	// not the stdout stream. Echo there only when a debugger is attached.
	if (FPlatformMisc::IsDebuggerPresent())
	{
		FPlatformMisc::LowLevelOutputDebugString(*FString(CharArray.GetData()));
	}
#endif // !UE_BUILD_SHIPPING
}

static void PrintUsage()
{
const TCHAR* const Usage = TEXT(R"(Usage:
	UnrealAssetStringify [OPTION]... FILE

Options:
	--save, -s         Save the stringified output to Engine\Programs\UnrealAssetStringify\Saved
	                   instead of simply printing it
	--save=PATH, -s=PATH
	                   Save the stringified output to an explicit file path
	--force, -f        Overwrite the output file if it already exists
	--on-disk-overrides
	                   Add a top-level "__OverriddenPropertiesOnDisk" block to each
	                   asset's JSON: the override operations and override sub-arrays
	                   decoded straight from the package file's tagged-property
	                   streams, bypassing the loader. Off by default.
	--batch=PATH       Process a batch of assets described by a JSON file.
	                   In batch mode FILE is not required. Each asset's JSON is
	                   streamed to stdout (one document per asset, in command order)
	                   unless saving is enabled via --save, the "Save" option, or a
	                   per-command "OutputJson". Command-line --save / --force /
	                   --on-disk-overrides apply to every command and combine with
	                   the JSON "Options".
	--daemon           Long-lived mode: read stringify requests from stdin (one per
	                   line) and answer on stdout. FILE is not required. For each
	                   request a one-line JSON result header is written first,
	                   followed -- on success, when not saving -- by exactly "Bytes"
	                   UTF-8 bytes of the asset JSON and a newline separator. Saving
	                   works like the other modes: command-line --save / --force
	                   apply to every request, and a per-request "OutputJson" names
	                   an explicit output file (and implies saving). Saved results
	                   report their path in the header and carry no payload.
	                   EOF on stdin shuts the daemon down.

Daemon request format (one per line on stdin):
	A bare path:        D:\foo\bar.uasset
	or a JSON object:   {"InputAsset": "D:\\foo\\bar.uasset", "Id": "optional-token",
	                     "OutputJson": "optional-explicit-output-path"}

Daemon result header (one line of compact JSON, newline terminated):
	{"Status":"Ok","InputAsset":"D:\\foo\\bar.uasset","Package":"/Game/Bar","Code":0,"Bytes":1234}
	Status is "Ok" (payload follows) or "Error" (no payload; the "Error" field
	carries a machine-readable tag). When the result was saved to a file the
	header instead carries "Saved" (the written path), no payload follows, and
	"Bytes" is the byte count written. "Id" is echoed back when the request
	supplied one.

Batch file format:
	{
	    "Options": { "Save": true, "Force": true, "OnDiskOverrides": true },
	    "Commands": [
	        {"InputAsset": "D:\\foo\\bar.uasset", "OutputJson": "D:\\result\\bar_uas.json"}
	    ]
	}
	Options and per-command OutputJson are optional. "OnDiskOverrides" is the
	batch equivalent of --on-disk-overrides. With no save enabled, the
	stringified JSON for every command is written to stdout instead of to files.

Example:
	UnrealAssetStringify.exe "D:\Path\To\A.uasset"
	UnrealAssetStringify.exe --save "D:\Path\To\A.uasset"
	UnrealAssetStringify.exe --save="D:\Output\A.json" "D:\Path\To\A.uasset"
	UnrealAssetStringify.exe -s="D:\Output\A.json" -f "D:\Path\To\A.uasset"
	UnrealAssetStringify.exe --on-disk-overrides "D:\Path\To\A.uasset"
	UnrealAssetStringify.exe --batch="D:\temp\batch.json"
	UnrealAssetStringify.exe --daemon   (then feed asset paths on stdin))");
	UE_LOGFMT(LogUnrealAssetStringify, Display, "{Usage}", Usage);
}

// Collects every UObject created during a span of work (defined below); referenced by
// IsolateAndCleanupCreatedObjects's declaration before its full definition appears.
class FUASObjectCreationCollector;

namespace UE::Private
{
	bool TryInferPackageName(FStringView Filename, FString& OutResult);
	void EnsureMountPointExists(const FString& PackageName);
	bool TryGetContentRelativeSubPath(FStringView Filename, FString& OutSubPath);

	enum class EReturnCodes : int32
	{
		Success,
		BadCommandlineArgs,
		MissingFile,
		BadAsset,
		BadPackageName,
		FileAlreadyExists,
		CouldNotCreateResultFile,
		CouldNotWriteResultFile,
		Cooked
	};
	static const UTF8CHAR* LexToString(EReturnCodes Code);

	// Loads a uasset and produces its stringified JSON. This is the shared core used by
	// all modes -- it does the load + stringify and nothing else (no output, no cleanup). 
	//
	// On EReturnCodes::Success the asset loaded and OutJson holds its JSON. Any other
	// return code is a failure and OutJson/OutPackageName are unspecified.
	// bOnDiskOverrides adds the top-level block built by UE::AssetStringify::BuildOnDiskOverridesJson.
	static EReturnCodes LoadAndStringifyAsset(FStringView Filename, bool bOnDiskOverrides, UPackage*& OutPackage, FUtf8String& OutJson, FString& OutPackageName);

	// Moves every object created while loading an asset out of the way so the next asset
	// minted in the same process starts clean: packages are renamed under /Temp and type
	// objects (UField) are renamed aside so a later asset's short-name type lookup can't
	// bind to a stale, differently-shaped placeholder from an earlier one. 
	// 
	// Optionally runs a low-frequency GC + property bag purge once the object array grows
	// past UAS_GCObjectThreshold, which is what bounds UObject growth across an unbounded
	// daemon/batch run.
	static void IsolateAndCleanupCreatedObjects(const ::FUASObjectCreationCollector& Collector);

	// Emits one daemon result header on stdout: a single line of compact JSON, newline
	// terminated. This always precedes the (optional) payload so the consumer learns the
	// outcome and the exact payload length before reading any bytes.
	//   Status : "Ok" (payload follows, unless "Saved" is present) | "Error" (no payload)
	//   Bytes  : exact UTF-8 byte length of the payload (0 if none). When the result was
	//            saved to disk instead of streamed, this is the byte count written.
	//   Saved  : present only when the result was written to a file (its path); no
	//            payload follows in that case.
	//   The newline that separates the payload from the next record is NOT counted.
	static void WriteResultHeader(
		FUtf8StringView Status,
		const FString& Input,
		const FString& PackageName,
		int32 Code,
		int32 PayloadBytes,
		FUtf8StringView ErrorTag,
		const FString& Id,
		const FString& SavedPath = FString());

	// Writes stringified asset JSON to a file -- the one save implementation shared by
	// single-file, batch, and daemon modes so every mode derives identical output paths.
	// ExplicitPath names the output file directly; when empty the default path is
	// derived from the loaded package's recorded name and the asset's on-disk location
	// (see the implementation). OutDestinationFile reports the path that was written
	// (or would have been, on failure).
	EReturnCodes SaveStringifiedJson(
		const FUtf8String& Json,
		const UPackage* Package,
		FStringView Filename,
		const FString& ExplicitPath,
		bool bForce,
		FString& OutDestinationFile);
}

// Returns a best guess package name given a filename that may or may not be
// in an actual project folder. Doesn't bother looking for conventional
// project structure as that would be slow. This means that assets in /Game/
// will be somewhat mangled, but that seems fine to me. Most packages
// now record their location in the project summary:
bool UE::Private::TryInferPackageName(FStringView Filename, FString& OutResult)
{
	OutResult = FPaths::ChangeExtension(FString(Filename), TEXT(""));
	FPaths::NormalizeFilename(OutResult);
	int32 ColonIndex;
	if (OutResult.FindChar(TEXT(':'), ColonIndex))
	{
		OutResult = OutResult.RightChop(ColonIndex + 1);
	}
	// if the filename has '/Content/' in it then assume the preceding folder
	// is the project name, and the sub folder follows the content folder:
	const FString ContentToken = TEXT("/Content/");
	int32 ContentIndex = OutResult.Find(ContentToken, ESearchCase::IgnoreCase, ESearchDir::FromStart);
	if (ContentIndex != INDEX_NONE)
	{
		// Extract the "root folder" before /Content/
		FString RootFolder = OutResult.Left(ContentIndex);
		FPaths::NormalizeDirectoryName(RootFolder);

		// Take the subpath *after* /Content/
		FString SubPath = OutResult.Mid(ContentIndex + ContentToken.Len());

		// Build virtual package root (e.g. /ProjectName/), aka shorten the root:
		FString RootName = FPaths::GetCleanFilename(RootFolder);
		// Recombine the root and subpath:
		FString PackagePath = FString::Printf(TEXT("/%s/%s"), *RootName, *SubPath);

		// Assign result and validate
		OutResult = MoveTemp(PackagePath);
		FPackageName::RegisterMountPoint(OutResult, OutResult);
		check(FPackageName::IsValidLongPackageName(OutResult, true));
		return true;
	}
	else
	{
		// If the filename does not have a /Content/ folder then the best
		// we can do is drop the drive letter:
		FString ErrorMessage;
		if(FPackageName::TryConvertFilenameToLongPackageName(OutResult, OutResult, &ErrorMessage))
		{
			FPackageName::RegisterMountPoint(OutResult, OutResult);
			check(FPackageName::IsValidLongPackageName(OutResult, true));
			return true;
		}
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Failed to infer package name: {Error}", ErrorMessage);
	}
	return false;
}

// Without the normal engine initialization state machine we'll have no mount points,
// but faking them allows CoreUObject code to be opinionated about the existence
// of mount points:
void UE::Private::EnsureMountPointExists(const FString& PackageName)
{
	int32 SecondSlashIndex = INDEX_NONE;
	if(PackageName.Len() > 1 &&
		PackageName.RightChop(1).FindChar(TEXT('/'), SecondSlashIndex))
	{
		const FString PackageRoot = PackageName.Left(SecondSlashIndex + 2); // include both slashes: "/Root/"
		if(!FPackageName::MountPointExists(PackageRoot))
		{
			FPackageName::RegisterMountPoint(PackageRoot, PackageRoot);
		}
	}
}

// Returns the asset's on-disk location relative to its /Content/ folder, with the
// drive, the /Content/ prefix, and the file extension stripped (e.g.
// "Developers/DragonFly/Materials/MI_Foo"). This is useful for preventing assets
// with stale package paths (due to filesystem duplication) from colliding
// with eachother when using --save
bool UE::Private::TryGetContentRelativeSubPath(FStringView Filename, FString& OutSubPath)
{
	FString Normalized = FPaths::ChangeExtension(FString(Filename), TEXT(""));
	FPaths::NormalizeFilename(Normalized);

	const FStringView ContentToken = TEXT("/Content/");
	const int32 ContentIndex = Normalized.Find(ContentToken, ESearchCase::IgnoreCase, ESearchDir::FromStart);
	if(ContentIndex == INDEX_NONE)
	{
		return false;
	}
	OutSubPath = Normalized.Mid(ContentIndex + ContentToken.Len());
	return !OutSubPath.IsEmpty();
}

// Collects every UObject created during a span of work - useful for quickly
// moving created objects out of the way in between batch iterations. A full
// gc can still be run when memory pressure requires
class FUASObjectCreationCollector : public FUObjectArray::FUObjectCreateListener
{
public:
	TArray<const UObjectBase*> Created;

	virtual void NotifyUObjectCreated(const UObjectBase* Object, int32 /*Index*/) override
	{
		Created.Add(Object);
	}

	virtual void OnUObjectArrayShutdown() override
	{
		// Only reached if the array tears down while we're still registered (it isn't,
		// in normal operation -- we unregister after each asset). Defensive cleanup.
		GUObjectArray.RemoveUObjectCreateListener(this);
	}
};

struct FUnrealAssetStringifyArgs
{
	// options:
	bool bSave = false;
	FString SavePath;   // explicit output path; empty means use default save dir
	bool bForce = false;
	bool bOnDiskOverrides = false;
	// batch mode:
	FString BatchFile;  // path to batch JSON; if set, Filename/bSave/SavePath are ignored
	// daemon mode:
	bool bDaemon = false; // if set, read requests from stdin and stream results to stdout
	// required inputs (single-file mode):
	FString Filename;

	static bool ParseArgs(int32 ArgC, TCHAR* const ArgV[], FUnrealAssetStringifyArgs& OutArgs);
	static int32 StringifyFile(FStringView Filename, const FUnrealAssetStringifyArgs& InArgs);
	static int32 RunBatch(const FUnrealAssetStringifyArgs& InArgs);
	static int32 RunDaemon(const FUnrealAssetStringifyArgs& InArgs);
};

bool FUnrealAssetStringifyArgs::ParseArgs(int32 ArgC, TCHAR* const ArgV[], FUnrealAssetStringifyArgs& OutArgs)
{
	// Helper: check if Arg matches a flag name with an optional =VALUE suffix.
	// Returns true when the flag matches; if a value is present it is placed in OutValue.
	auto TryParseFlag = [](FStringView Arg, FStringView Flag, FString& OutValue) -> bool
	{
		if(!Arg.StartsWith(Flag))
		{
			return false;
		}
		const FStringView Remainder = Arg.Mid(Flag.Len());
		if(Remainder.IsEmpty())
		{
			OutValue = TEXT("");
			return true;
		}
		if(Remainder[0] == TEXT('='))
		{
			OutValue = FString(Remainder.Mid(1));
			return true;
		}
		return false; // e.g. "--saves" should not match "--save"
	};

	// Scan all args except argv[0]; the positional FILE (if any) is the last non-flag arg.
	int32 FilenameIndex = -1;
	for(int32 I = 1; I < ArgC; ++I)
	{
		const FStringView Arg(ArgV[I]);
		FString Value;
		if(TryParseFlag(Arg, TEXT("--save"), Value) || TryParseFlag(Arg, TEXT("-s"), Value))
		{
			OutArgs.bSave = true;
			OutArgs.SavePath = MoveTemp(Value);
		}
		else if(Arg == TEXT("--force") || Arg == TEXT("-f"))
		{
			OutArgs.bForce = true;
		}
		else if(Arg == TEXT("--on-disk-overrides"))
		{
			OutArgs.bOnDiskOverrides = true;
		}
		else if(TryParseFlag(Arg, TEXT("--batch"), Value))
		{
			OutArgs.BatchFile = MoveTemp(Value);
		}
		else if(Arg == TEXT("--daemon"))
		{
			OutArgs.bDaemon = true;
		}
		else if(!Arg.StartsWith(TEXT("-")))
		{
			FilenameIndex = I;
		}
	}

	if(FilenameIndex != -1)
	{
		OutArgs.Filename = ArgV[FilenameIndex];
	}
	// Daemon mode takes its inputs from stdin, so no positional FILE / batch file is required.
	return !OutArgs.Filename.IsEmpty() || !OutArgs.BatchFile.IsEmpty() || OutArgs.bDaemon;
}

const UTF8CHAR* UE::Private::LexToString(EReturnCodes Code)
{
	switch(Code)
	{
	case EReturnCodes::Success:                 return UTF8TEXT("Success");
	case EReturnCodes::BadCommandlineArgs:      return UTF8TEXT("BadCommandlineArgs");
	case EReturnCodes::MissingFile:             return UTF8TEXT("MissingFile");
	case EReturnCodes::BadAsset:                return UTF8TEXT("BadAsset");
	case EReturnCodes::BadPackageName:          return UTF8TEXT("BadPackageName");
	case EReturnCodes::FileAlreadyExists:       return UTF8TEXT("FileAlreadyExists");
	case EReturnCodes::CouldNotCreateResultFile:return UTF8TEXT("CouldNotCreateResultFile");
	case EReturnCodes::CouldNotWriteResultFile: return UTF8TEXT("CouldNotWriteResultFile");
	case EReturnCodes::Cooked:                  return UTF8TEXT("Cooked");
	default:                                    return UTF8TEXT("Unknown");
	}
}

// The layouts of every module that has some: the reader of each package tries them on its exports.
static TConstArrayView<UE::FNativeLayoutDeclaration> GetExportDataLayouts()
{
	static const TArray<UE::FNativeLayoutDeclaration> Declarations = []()
	{
		TArray<UE::FNativeLayoutDeclaration> Result(UE::EdGraphStandalone::GetExportDataLayouts());
		Result.Append(UE::DataTableStandalone::GetExportDataLayouts());
		return Result;
	}();
	return Declarations;
}

UE::Private::EReturnCodes UE::Private::LoadAndStringifyAsset(FStringView Filename, bool bOnDiskOverrides, UPackage*& OutPackage, FUtf8String& OutJson, FString& OutPackageName)
{
	OutJson.Reset();
	OutPackageName.Reset();

	FPackagePath PackagePath = FPackagePath::FromLocalPath(Filename);
	UPackage* Package = CreatePackage(*PackagePath.GetPackageName());
	check(Package);
	OutPackage = Package;
	TOptional<UE::FNativeLayoutReader> LayoutReader;
	{
		if(!IFileManager::Get().FileExists(*FString(Filename)))
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error, "Could not find file: \"{File}\"", Filename);
			return EReturnCodes::MissingFile;
		}

		TRefCountPtr<FUObjectSerializeContext> LoadContext(FUObjectThreadContext::Get().GetSerializeContext());
		BeginLoad(LoadContext);
		FLinkerLoad* Linker = FLinkerLoad::CreateLinker(LoadContext, Package, PackagePath, LOAD_NoVerify|LOAD_DisableEngineVersionChecks);
		if(!Linker)
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error, "Could not read file as a uasset: {File}", Filename);
			return EReturnCodes::BadAsset;
		}
		if((Linker->Summary.GetPackageFlags() & PKG_Cooked) != 0)
		{
			// we can't load cooked packages yet because the cooked format is not interpretable
			// without the native code:
			UE_LOGFMT(LogUnrealAssetStringify, Warning, "Cannot load {File} because it has been cooked and does not have tagged data", Filename);
			return EReturnCodes::Cooked;
		}
		// GetPackageName isn't going to work for us, but we can rename the package to the one
		// stored in the asset, which will match user expectation:
		if(Linker->Summary.PackageName != FName())
		{
			// Registering the mount point allows FPackageName::IsValidLongPackageName to
			// identify the package as valid:
			UE::Private::EnsureMountPointExists(Linker->Summary.PackageName);
			Package->Rename(*Linker->Summary.PackageName);
		}
		else
		{
			// The package predates the inclusion of the packagename in the summary
			// lets try to infer a reasonable package name. TryInferPackageName cannot 
			// efficiently determine /Game/, so there will be quirks.
			FString InferredPackageName;
			if(UE::Private::TryInferPackageName(Filename, InferredPackageName))
			{
				Package->Rename(*InferredPackageName);
			}
			else
			{
				UE_LOGFMT(LogUnrealAssetStringify, Error,
					"Cannot infer package name for {File} consider resaving the asset to add an explicit package name", Filename);
				return EReturnCodes::BadPackageName;
			}
		}
		check(Linker);
		Linker->LoadAllObjects(false);
		LayoutReader.Emplace(*Linker, GetExportDataLayouts());
		LayoutReader->BindImports();
		EndLoad(LoadContext);
	}

	OutPackageName = Package->GetPathName();

	OutJson = UE::JsonObjectGraph::Stringify(
		{Package},
		FJsonStringifyOptions(EJsonStringifyFlags::WriteObjectFlagsWithNames)
	);
	if(OutJson.IsEmpty())
	{
		OutJson = "{}"; // This can happen for packages that have no objects, but are otherwise well formed...
	}

	if(bOnDiskOverrides)
	{
		// Read from the file we were given rather than a package-name lookup, since the mount
		// points registered above are fake and do not map back to disk.
		const FUtf8String OverridesJson = UE::AssetStringify::BuildOnDiskOverridesJson(OutPackageName, FString(Filename));
		if(!UE::AssetStringify::InjectTopLevelJsonBlock(OutJson, UE::AssetStringify::OnDiskOverridesKey, OverridesJson))
		{
			UE_LOGFMT(LogUnrealAssetStringify, Warning,
				"Could not add the on-disk overrides block for {File}; it is omitted", Filename);
		}
	}
	return EReturnCodes::Success;
}

void UE::Private::IsolateAndCleanupCreatedObjects(const FUASObjectCreationCollector& Collector)
{
	// Process-lifetime counter that keeps every /Temp rename target unique across calls,
	// so a batch command and a later daemon request can never produce the same name.
	static int32 UniqueTag = 0;
	++UniqueTag;

	// Filter the created objects into the UPackages and type objects (UField) we
	// move aside below. Two-pass to avoid mutating the array while iterating it
	// (Rename changes the object's registered FName).
	TArray<UPackage*> NewPackages;
	TArray<UField*> NewTypes;
	for(const UObjectBase* Created : Collector.Created)
	{
		// Created pointers are stable: nothing has been GC'd since the listener
		// fired (GC, if any, happens at the end of this function).
		UObject* Obj = static_cast<UObject*>(const_cast<UObjectBase*>(Created));
		if(UPackage* Pkg = Cast<UPackage>(Obj))
		{
			NewPackages.Add(Pkg);
		}
		// buried deep in PropertyHelper.cpp is an old short object name
		// search - defend against it by renaming these aside:
		else if(UField* Field = Cast<UField>(Obj))
		{
			NewTypes.Add(Field);
		}
	}

	// Closes the package files: nothing reads them once the package is stringified.
	for(UPackage* Package : NewPackages)
	{
		ResetLoaders(Package);
	}
	DeleteLoaders();

	// Move aside the packages first (path-level isolation, as before).
	for(int32 DiscardIdx = 0; DiscardIdx < NewPackages.Num(); ++DiscardIdx)
	{
		NewPackages[DiscardIdx]->Rename(
			*FString::Printf(TEXT("/Temp/UAS_Discarded_%d_%d"), UniqueTag, DiscardIdx),
			nullptr,
			REN_DontCreateRedirectors | REN_NonTransactional);
	}

	// Rename placeholder types aside:
	for(int32 DiscardIdx = 0; DiscardIdx < NewTypes.Num(); ++DiscardIdx)
	{
		NewTypes[DiscardIdx]->Rename(
			*FString::Printf(TEXT("UAS_DiscardedType_%d_%d"), UniqueTag, DiscardIdx),
			nullptr,
			REN_DontCreateRedirectors | REN_NonTransactional);
	}

	// And purge the ido cache.. don't want IDOs being picked up across assets
	// as it can change property order:
	UE::PurgeInstanceDataObjectTypeCaches();

	// Object-array size at which we run a GC between assets. Comfortably under the 2M
	// gc.MaxObjectsInProgram cap (set in TSConfigReadyForUse) so a single large asset
	// loaded after the check still has headroom before hitting the hard ceiling.
	constexpr int32 UAS_GCObjectThreshold = 1500000;

	// Low-frequency GC to bound the object array on very large/long runs:
	if(GUObjectArray.GetObjectArrayNum() > UAS_GCObjectThreshold)
	{
		CollectGarbage(RF_NoFlags);

		// FPropertyBagRepository seems to not be gc safe, manualy purge:
		UE::FPropertyBagRepository::Get().PurgeAllAssociations();
	}
}

UE::Private::EReturnCodes UE::Private::SaveStringifiedJson(
	const FUtf8String& Json,
	const UPackage* Package,
	FStringView Filename,
	const FString& ExplicitPath,
	bool bForce,
	FString& OutDestinationFile)
{
	if(!ExplicitPath.IsEmpty())
	{
		// Explicit path supplied via --save=PATH / -s=PATH or a per-command OutputJson
		OutDestinationFile = ExplicitPath;
		FPaths::NormalizeFilename(OutDestinationFile);
	}
	else
	{
		// Default path: Saved/<package-path>_uas.json
		// _uas is a fingerprint for UnrealAssetStringify, .json is the extension
		//
		// The package was renamed during load to the name recorded inside the asset
		// (Linker->Summary.PackageName), which can be stale if the file was moved
		// on disk after its last save - use TryGetContentRelativeSubPath to get
		// a file based name and avoid contention on a filename:
		FString DestPackagePath = Package->GetPathName();
		FString OnDiskSubPath;
		if(UE::Private::TryGetContentRelativeSubPath(Filename, OnDiskSubPath))
		{
			// Mount root = leading "/Root" of the recorded package name.
			FString MountRoot = DestPackagePath;
			int32 SecondSlashIndex = INDEX_NONE;
			if(DestPackagePath.Len() > 1 &&
				DestPackagePath.RightChop(1).FindChar(TEXT('/'), SecondSlashIndex))
			{
				MountRoot = DestPackagePath.Left(SecondSlashIndex + 1);
			}
			DestPackagePath = MountRoot / OnDiskSubPath;
		}

		OutDestinationFile =
			FPaths::ProjectSavedDir() +
			DestPackagePath +
			FString(TEXT("_uas.json"));
	}

	if(IFileManager::Get().FileExists(*OutDestinationFile) && !bForce)
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error,
			"Output file already exists: {File} (use --force / -f to overwrite)", OutDestinationFile);
		return EReturnCodes::FileAlreadyExists;
	}

	TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateDebugFileWriter(*OutDestinationFile));
	if(!FileArchive) // failed to create a file
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error,
			"Failed to create result file {File}", OutDestinationFile);
		return EReturnCodes::CouldNotCreateResultFile;
	}

	FileArchive->Serialize((void*)Json.GetCharArray().GetData(), Json.GetCharArray().Num() - 1);
	if(FileArchive->IsError()) // error during writing, likely disk space
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error,
			"Failed to write result file {File}", OutDestinationFile);
		return EReturnCodes::CouldNotWriteResultFile;
	}
	UE_LOGFMT(LogUnrealAssetStringify, Display,
		"Wrote result file: {File}", OutDestinationFile);
	return EReturnCodes::Success;
}

int32 FUnrealAssetStringifyArgs::StringifyFile(FStringView Filename, const FUnrealAssetStringifyArgs& InArgs)
{
	UPackage* Package = nullptr;
	FUtf8String Json;
	FString PackageName;
	UE::Private::EReturnCodes LoadRet = UE::Private::LoadAndStringifyAsset(Filename, InArgs.bOnDiskOverrides, Package, Json, PackageName);
	if(LoadRet != UE::Private::EReturnCodes::Success)
	{
		return (int32)LoadRet;
	}

	// output, either to console or to a file:
	if(!InArgs.bSave)
	{
		// Emit the JSON on stdout only; diagnostics are routed to stderr.
		WriteJsonToStdout(Json);
		return (int32)UE::Private::EReturnCodes::Success;
	}

	FString DestinationFile;
	return (int32)UE::Private::SaveStringifiedJson(
		Json, Package, Filename, InArgs.SavePath, InArgs.bForce, DestinationFile);
}

int32 FUnrealAssetStringifyArgs::RunBatch(const FUnrealAssetStringifyArgs& InArgs)
{
	// Force the GC referencer singleton (UGCObjectReferencer) into existence now - we made need it
	FGCObject::StaticInit();

	const FString& BatchFilePath = InArgs.BatchFile;
	FString JsonText;
	if(!FFileHelper::LoadFileToString(JsonText, *BatchFilePath))
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Could not read batch file: {File}", BatchFilePath);
		return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
	}

	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if(!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Could not parse batch file as JSON: {File}", BatchFilePath);
		return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
	}

	// Options come from two places: the command line (InArgs, e.g. --save / --force)
	// and the batch file's "Options" object. Either source can enable an option; the
	// command line can't switch one off that the JSON turned on (the OR below). This
	// keeps the batch file self-contained while still honoring command-line flags
	bool bForce = InArgs.bForce;
	bool bSave  = InArgs.bSave;
	bool bOnDiskOverrides = InArgs.bOnDiskOverrides;
	const TSharedPtr<FJsonObject>* OptionsObj;
	if(Root->TryGetObjectField(TEXT("Options"), OptionsObj))
	{
		bool bOpt = false;
		if((*OptionsObj)->TryGetBoolField(TEXT("Force"), bOpt)) { bForce |= bOpt; }
		if((*OptionsObj)->TryGetBoolField(TEXT("Save"), bOpt))  { bSave  |= bOpt; }
		if((*OptionsObj)->TryGetBoolField(TEXT("OnDiskOverrides"), bOpt)) { bOnDiskOverrides |= bOpt; }
	}

	// Read the commands array
	const TArray<TSharedPtr<FJsonValue>>* CommandsArray;
	if(!Root->TryGetArrayField(TEXT("Commands"), CommandsArray))
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Batch file missing \"Commands\" array: {File}", BatchFilePath);
		return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
	}

	int32 CommandIndex = 0;
	for(const TSharedPtr<FJsonValue>& CommandValue : *CommandsArray)
	{
		const TSharedPtr<FJsonObject>* CommandObj;
		if(!CommandValue->TryGetObject(CommandObj))
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error, "Command {CommandIndex} is not a JSON object", CommandIndex);
			return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
		}

		FString InputAsset, OutputJson;
		if(!(*CommandObj)->TryGetStringField(TEXT("InputAsset"), InputAsset))
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error,
				"Command {CommandIndex} missing \"InputAsset\" field", CommandIndex);
			return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
		}
		// OutputJson is optional. When present it is an explicit save path for this
		// command (and implies saving even when the global Save option is off). When
		// omitted, the command saves to the default package-derived path if saving is
		// enabled, or otherwise streams its JSON to stdout (see StringifyFile).
		(*CommandObj)->TryGetStringField(TEXT("OutputJson"), OutputJson);

		FUnrealAssetStringifyArgs CommandArgs;
		// Save this command if saving is enabled globally, or it names its own path.
		CommandArgs.bSave    = bSave || !OutputJson.IsEmpty();
		CommandArgs.SavePath = MoveTemp(OutputJson);
		CommandArgs.bForce   = bForce;
		CommandArgs.bOnDiskOverrides = bOnDiskOverrides;
		CommandArgs.Filename = InputAsset;

		// Track every UObject created during this asset's load via a create-listener.
		// (Index-range scanning is unreliable once we GC between assets -- freed slots
		// are recycled below GetObjectArrayNum(), so post-GC objects fall outside the
		// old [watermark, end) range. See FUASObjectCreationCollector.)
		FUASObjectCreationCollector Collector;
		GUObjectArray.AddUObjectCreateListener(&Collector);

		int32 Ret = StringifyFile(CommandArgs.Filename, CommandArgs);

		// Stop tracking now -- StringifyFile has finished loading (EndLoad called), so
		// every object this asset created is in Collector.Created and fully constructed.
		GUObjectArray.RemoveUObjectCreateListener(&Collector);

		// Stringify didn't crash, report progress:
		UE_LOGFMT(LogUnrealAssetStringify, Display, "Stringified '{Asset}' (result {Result})", CommandArgs.Filename, Ret);

		// Move the asset's created objects aside (and run the low-frequency GC if the
		// object array has grown large) so the next command starts clean:
		UE::Private::IsolateAndCleanupCreatedObjects(Collector);

		if(Ret != (int32)UE::Private::EReturnCodes::Success)
		{
			// Treat it as a soft failure so we can continue on with the batch
			// crashes obviously will force the caller to retry or skip - but 
			// failures to write files are harmless:
			UE_LOGFMT(LogUnrealAssetStringify, Warning,
				"Command {CommandIndex} ({Asset}) failed with code {Result}; continuing with next asset.",
				CommandIndex, CommandArgs.Filename, Ret);
		}
		++CommandIndex;
	}

	UE_LOGFMT(LogUnrealAssetStringify, Display, "Batch complete: {AssetCount} asset(s) processed", CommandIndex);
	return (int32)UE::Private::EReturnCodes::Success;
}

void UE::Private::WriteResultHeader(
	FUtf8StringView Status,
	const FString& Input,
	const FString& PackageName,
	int32 Code,
	int32 PayloadBytes,
	FUtf8StringView ErrorTag,
	const FString& Id,
	const FString& SavedPath)
{
	// Serialize directly into a UTF-8 buffer: the writer is templated on UTF8CHAR,
	// so the header is built in the same encoding as the payload and is emitted with
	// a single byte-exact fwrite -- no TCHAR->UTF8 re-encode of the finished string.
	// The dynamic FString values (Input/PackageName/Id) are converted once each by the
	// writer's print policy as they're escaped; keys, Status, and ErrorTag are already
	// UTF-8 literals and blit straight through.
	FUtf8String HeaderJson;
	TSharedRef<TJsonWriter<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>> Writer =
		TJsonWriterFactory<UTF8CHAR, TCondensedJsonPrintPolicy<UTF8CHAR>>::Create(&HeaderJson);
	Writer->WriteObjectStart();
	Writer->WriteValue(UTF8TEXT("Status"), Status);
	Writer->WriteValue(UTF8TEXT("InputAsset"), Input);
	if(!PackageName.IsEmpty())
	{
		Writer->WriteValue(UTF8TEXT("Package"), PackageName);
	}
	Writer->WriteValue(UTF8TEXT("Code"), Code);
	Writer->WriteValue(UTF8TEXT("Bytes"), PayloadBytes);
	if(!ErrorTag.IsEmpty())
	{
		Writer->WriteValue(UTF8TEXT("Error"), ErrorTag);
	}
	if(!SavedPath.IsEmpty())
	{
		Writer->WriteValue(UTF8TEXT("Saved"), SavedPath);
	}
	if(!Id.IsEmpty())
	{
		Writer->WriteValue(UTF8TEXT("Id"), Id);
	}
	Writer->WriteObjectEnd();
	Writer->Close();

	// HeaderJson now holds UTF-8 bytes; write them straight to stdout (binary mode).
	const TArray<UTF8CHAR>& HeaderChars = HeaderJson.GetCharArray();
	if(HeaderChars.Num() > 1) // Num() includes the null terminator
	{
		fwrite(HeaderChars.GetData(), sizeof(UTF8CHAR), HeaderChars.Num() - 1, stdout);
	}
	fputc('\n', stdout);
}

// Daemon mode: a long-lived process that stringifies assets named on stdin and answers
// on stdout, so a driver can walk a whole project without paying an engine boot per
// asset. Results stream back as payloads by default, or are saved to disk exactly like
// a --save invocation when saving is enabled (command-line --save/--force, or a
// per-request OutputJson naming an explicit output file).
//
// Write one request per line, then close stdin to shut the daemon down. A request is
// either a bare path to a .uasset or a JSON object carrying an optional Id (echoed back
// so asynchronous callers can correlate responses) and an optional OutputJson:
//   D:\Project\Content\Foo.uasset
//   {"InputAsset":"D:\\Project\\Content\\Foo.uasset","Id":"42"}
//
// Each request produces a one-line JSON header. On success it reports the payload length
// and is immediately followed by that many bytes of asset JSON; a saved result instead
// reports the written path in "Saved" and carries no payload; an error carries a tag and
// no payload:
//   {"Status":"Ok","InputAsset":"...","Package":"/Game/Foo","Code":0,"Bytes":1234,"Id":"42"}
//   <1234 bytes of asset JSON>
//   {"Status":"Ok","InputAsset":"...","Package":"/Game/Foo","Code":0,"Bytes":1234,"Saved":"D:\\...\\Foo_uas.json","Id":"42"}
//   {"Status":"Error","InputAsset":"...","Code":3,"Error":"BadAsset","Id":"42"}
int32 FUnrealAssetStringifyArgs::RunDaemon(const FUnrealAssetStringifyArgs& InArgs)
{
	using UE::Private::EReturnCodes;
	using UE::Private::LoadAndStringifyAsset;
	using UE::Private::IsolateAndCleanupCreatedObjects;
	using UE::Private::LexToString;
	using UE::Private::WriteResultHeader;

	// Same rationale as RunBatch: force the GC referencer singleton into existence now:
	FGCObject::StaticInit();

	UE_LOGFMT(LogUnrealAssetStringify, Display,
		"Daemon ready: reading stringify requests from stdin (one per line; EOF to exit)");

	int32 RequestIndex = 0;

	// Read stdin line by line into a UTF-8 buffer. We read raw bytes and split on '\n'
	// ourselves so the framing is identical across platforms (stdin is in binary mode --
	// see main) and a lone '\r' from CRLF input is trimmed below. The bytes are UTF-8
	// (the wire encoding), so we accumulate them as-is and decode the whole line once
	// below -- widening each byte to TCHAR here would mangle non-ASCII asset paths.
	FUtf8String LineUtf8;
	auto ReadLine = [](FUtf8String& OutLine) -> bool
	{
		OutLine.Reset();
		bool bGotAny = false;
		for(;;)
		{
			const int Ch = fgetc(stdin);
			if(Ch == EOF)
			{
				return bGotAny; // false only when EOF hit with nothing buffered
			}
			bGotAny = true;
			if(Ch == '\n')
			{
				return true;
			}
			OutLine.AppendChar((UTF8CHAR)Ch);
		}
	};

	while(ReadLine(LineUtf8))
	{
		// Decode the line's UTF-8 bytes to a string for the JSON/path handling below.
		FString Line(LineUtf8);
		// Trim trailing CR (CRLF input) and surrounding whitespace.
		Line.TrimStartAndEndInline();
		if(Line.IsEmpty())
		{
			continue; // ignore blank lines
		}

		// A request is either a bare path or a JSON object with InputAsset/Id/OutputJson.
		FString InputAsset;
		FString Id;
		FString OutputJson;
		if(Line.StartsWith(TEXT("{")))
		{
			TSharedPtr<FJsonObject> ReqObj;
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Line);
			if(!FJsonSerializer::Deserialize(Reader, ReqObj) || !ReqObj.IsValid() ||
				!ReqObj->TryGetStringField(TEXT("InputAsset"), InputAsset) || InputAsset.IsEmpty())
			{
				UE_LOGFMT(LogUnrealAssetStringify, Error,
					"Daemon request {RequestIndex} is not a valid JSON object with InputAsset", RequestIndex);
				WriteResultHeader(UTF8TEXT("Error"), Line, FString(), (int32)EReturnCodes::BadCommandlineArgs,
					0, UTF8TEXT("BadRequest"), FString());
				fflush(stdout);
				++RequestIndex;
				continue;
			}
			ReqObj->TryGetStringField(TEXT("Id"), Id);
			// OutputJson mirrors the batch command field: an explicit save path for this
			// request, implying saving even when --save wasn't on the command line.
			ReqObj->TryGetStringField(TEXT("OutputJson"), OutputJson);
		}
		else
		{
			InputAsset = Line;
		}

		// Save this request if saving is enabled globally, or it names its own path --
		// the same rule batch commands follow.
		const bool bSaveThis = InArgs.bSave || !OutputJson.IsEmpty();

		// Track every UObject created during this asset's load so we can move them aside
		// afterwards -- identical to the batch loop.
		FUASObjectCreationCollector Collector;
		GUObjectArray.AddUObjectCreateListener(&Collector);

		UPackage* Package = nullptr;
		FUtf8String Json;
		FString PackageName;
		const EReturnCodes Ret = LoadAndStringifyAsset(InputAsset, InArgs.bOnDiskOverrides, Package, Json, PackageName);

		GUObjectArray.RemoveUObjectCreateListener(&Collector);

		if(Ret != EReturnCodes::Success)
		{
			// Failure: header only, no payload. The error tag identifies the cause and the
			// consumer keeps reading.
			WriteResultHeader(UTF8TEXT("Error"), InputAsset, PackageName, (int32)Ret, 0, LexToString(Ret), Id);
		}
		else if(bSaveThis)
		{
			// Save to disk exactly like a --save invocation would, and report the written
			// path in the header instead of streaming a payload. A save failure is a soft
			// error for this request; the daemon keeps serving.
			FString DestinationFile;
			const EReturnCodes SaveRet = UE::Private::SaveStringifiedJson(
				Json, Package, InputAsset, OutputJson, InArgs.bForce, DestinationFile);
			if(SaveRet == EReturnCodes::Success)
			{
				const int32 WrittenBytes = Json.GetCharArray().Num() > 1 ? Json.GetCharArray().Num() - 1 : 0;
				// Default-derived paths are engine-relative; report an absolute path so
				// consumers need not know the daemon's working directory.
				WriteResultHeader(UTF8TEXT("Ok"), InputAsset, PackageName, (int32)SaveRet, WrittenBytes,
					FUtf8StringView(), Id, FPaths::ConvertRelativePathToFull(DestinationFile));
			}
			else
			{
				WriteResultHeader(UTF8TEXT("Error"), InputAsset, PackageName, (int32)SaveRet, 0,
					LexToString(SaveRet), Id);
			}
		}
		else
		{
			// Success: header announces the exact payload length, then the payload and a
			// trailing newline separator (the newline is not included in "Bytes").
			const int32 PayloadBytes = Json.GetCharArray().Num() > 1 ? Json.GetCharArray().Num() - 1 : 0;
			WriteResultHeader(UTF8TEXT("Ok"), InputAsset, PackageName, (int32)Ret, PayloadBytes, FUtf8StringView(), Id);
			WriteJsonToStdout(Json);
		}
		fflush(stdout);

		const int32 RetCode = (int32)Ret;
		UE_LOGFMT(LogUnrealAssetStringify, Display, "Stringified '{Asset}' (result {Result})", InputAsset, RetCode);

		// Move the asset's created objects aside (and GC if the array has grown large) so
		// the next request starts clean and the daemon's UObject growth stays bounded.
		IsolateAndCleanupCreatedObjects(Collector);

		++RequestIndex;
	}

	UE_LOGFMT(LogUnrealAssetStringify, Display, "Daemon shutting down: {RequestCount} request(s) processed", RequestIndex);
	return (int32)EReturnCodes::Success;
}

// --- CoreRedirects bootstrap round-trip workaround -------------------------
// FCoreRedirects::ReadRedirectsFromIni (called by InitUObject during PreInit)
// DESTROYS the [CoreRedirects] config sections after reading them
// (GConfig->RemoveSectionFromBranch, CoreRedirects.cpp: "We no longer need the
// redirect config data in memory so remove it entirely"). Our bootstrap cache is
// written *after* PreInit via SaveCurrentStateForBootstrap, so it snapshots a
// GConfig from which the redirect sections have already been deleted. Cached-start
// runs (-IniBootstrap) therefore load a config with no [CoreRedirects], InitUObject
// finds nothing to register, and assets resolve against stale pre-redirect import
// names (e.g. KismetMathLibrary:Add_FloatFloat instead of the LWC-redirected
// Add_DoubleDouble) -- non-deterministic vs cold-start runs.
//
// Workaround: snapshot the sections at TSConfigReadyForUse (fires before InitUObject 
// consumes them) and re-inject them into GConfig right before we write the bootstrap, 
// so the cache round-trips them.
static TMap<FString, TMap<FString, TArray<FString>>> GSavedCoreRedirectSections;

static int32 SnapshotCoreRedirectSections()
{
	GSavedCoreRedirectSections.Reset();
	int32 Total = 0;
	if(!GConfig)
	{
		return 0;
	}
	for(const FString& IniName : GConfig->GetFilenames())
	{
		TMap<FString, TArray<FString>> Keys;
		if(!GConfig->ForEachValueInSection(TEXT("CoreRedirects"), IniName,
			[&Keys, &Total](FName Key, const FString& Value)
			{
				Keys.FindOrAdd(Key.ToString()).Add(Value);
				++Total;
			}))
		{
			continue;
		}
		GSavedCoreRedirectSections.Add(IniName, MoveTemp(Keys));
	}
	return Total;
}

static int32 RestoreCoreRedirectSections()
{
	int32 Total = 0;
	if(!GConfig)
	{
		return 0;
	}
	for(const TPair<FString, TMap<FString, TArray<FString>>>& FilePair : GSavedCoreRedirectSections)
	{
		for(const TPair<FString, TArray<FString>>& KeyPair : FilePair.Value)
		{
			GConfig->SetArray(TEXT("CoreRedirects"), *KeyPair.Key, KeyPair.Value, FilePair.Key);
			Total += KeyPair.Value.Num();
		}
	}
	return Total;
}

// Ini bootstrap helpers, this improves execution time of individual UAS invocations:
FString GetIniBootstrapFilename()
{
	FCommandLine::Set(TEXT(""));
	static FString VersionString = TEXT("uas_delme");
	static bool bVersionStringInitialized = false;
	if(!bVersionStringInitialized)
	{
		// We use the exe to invalidate cached inis:
		TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateFileReader(
			FPlatformProcess::ExecutablePath()));
		if (FileArchive)
		{
			TArray<uint8> FileData;
			FileData.SetNum(FileArchive->TotalSize());
			FileArchive->Serialize(FileData.GetData(), FileData.Num());

			FBlake3 Hash;
			Hash.Update(FileData.GetData(), FileData.Num());
			VersionString = LexToString(Hash.Finalize());
			bVersionStringInitialized = true;
		}
	}
	return FString::Printf(TEXT("%s/Bootstrap-UnrealAssetStringify-%s.inis"), *FPaths::ProjectSavedDir(), *VersionString);
}

FString GetIniBootstrap()
{
	// if a cached version of the init exists return that:
	FString BootstrapFilename = GetIniBootstrapFilename();
	if(IFileManager::Get().FileExists(*BootstrapFilename))
	{
		return FString::Printf(TEXT(" -IniBootstrap=\"%s\""), *BootstrapFilename);
	}
	return "";
}

INT32_MAIN_INT32_ARGC_TCHAR_ARGV()
{
	FTaskTagScope Scope(ETaskTag::EGameThread);

#if PLATFORM_WINDOWS
	// Disable the Windows CRT's text-mode newline translation on the std streams 
	// so we can write raw UTF-8 bytes byte-for-byte (stdout must be exact JSON). 
	// This is about stream mode, not character encoding - POSIX has no text/binary 
	// distinction, so every other write site is a plain UTF-8 fwrite on all platforms.
	_setmode(_fileno(stdout), _O_BINARY);
	_setmode(_fileno(stderr), _O_BINARY);
	// Daemon mode reads requests from stdin; keep it binary too so line framing is
	// byte-exact (no CRT newline translation) and matches the stdout writers.
	_setmode(_fileno(stdin), _O_BINARY);
#endif

	// Route all engine log/diagnostic output to stderr, keeping stdout clean for
	// the JSON we emit. Added before PreInit so engine init logs are captured too.
	GLog->AddOutputDevice(new FStderrOutput());

	// Ini boot strap is a fairly critical optimization for standalone programs
	// without this large multiprocess workloads will be much slower, which 
	// inhibits testing:
	FString IniBootStrap = GetIniBootstrap();

	// silence some logs - LogEnum support could be improved,
	// NoPreviewPlatforms is a config optimization
	FString InitCommandLine = 
		TEXT(" -NODEFAULTLOG -LogCmds=\"LogConfig warning, LogLinker error, LogStreaming error, LogUObjectGlobals error, LogEnum error, LogExit error, LogTrace warning, LogCore warning\" -NoPreviewPlatforms") +
		IniBootStrap;

	using namespace UE::MainLoop;

	FContext Context(InitCommandLine);
	FLoop Loop(Context);
	ON_SCOPE_EXIT
	{ 
		FIoDispatcher::Shutdown(); 
		LLM(FLowLevelMemTracker::Get().UpdateStatsPerFrame());
		RequestEngineExit(TEXT("Exiting"));
	};

	FCommandLine::Set(*InitCommandLine);
	FLogSuppressionInterface::Get().ProcessConfigAndCommandLine();
	FCoreDelegates::TSConfigReadyForUse().AddLambda([]()
	{
		// 2m object budget is needed for batch mode, and accomodates very large assets, which do occasionally happen:
		GConfig->SetInt(TEXT("/Script/Engine.GarbageCollectionSettings"), TEXT("gc.MaxObjectsInProgram"), 2000000, GEngineIni);
		// Snapshot [CoreRedirects] now, before InitUObject reads-and-deletes them,
		// so we can put them back into the bootstrap cache (see helper comment).
		const int32 Snapshotted = SnapshotCoreRedirectSections();
		UE_LOGFMT(LogUnrealAssetStringify, Verbose,
			"Snapshotted {EntryCount} CoreRedirect entries across {IniCount} ini(s) for bootstrap round-trip",
			Snapshotted, GSavedCoreRedirectSections.Num());
	});
	// disable localization display string support, it is expensive to initialize:
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("Localization.DisplayStringSupport 2"), *GLog, nullptr);
	// ensure all needed ido and placeholder features are enabled
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("IDO.Enable 1"), *GLog, nullptr);
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("IDO.Placeholder.Enable 1"), *GLog, nullptr);
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("IDO.Placeholder.Feature.ReplaceMissingTypeImportsOnLoad 1"), *GLog, nullptr);
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("IDO.Placeholder.Feature.SerializeExportReferencesOnLoad 1"), *GLog, nullptr);
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("IDO.Placeholder.Feature.ReplaceMissingReinstancedTypes 1"), *GLog, nullptr);
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("IDO.Placeholder.Feature.ReplaceDeadClassInstanceTypes 1"), *GLog, nullptr);
	IConsoleManager::Get().ProcessUserConsoleInput(TEXT("s.AllowUnversionedContentInEditor 1"), *GLog, nullptr);
	GAllowCookedDataInEditorBuilds = true;
	FScopedAllowAbstractClassAllocation AllowAbstract; // mostly for UMulticastDelegateProperty

	AddProgramSteps(Loop);
	if (!Loop.Init())
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Failed to PreInit");
		return Context.GetExitCode();
	}
	UE::EdGraphStandalone::AddRedirectsToEngineTypes();

	if(IniBootStrap.IsEmpty())
	{
		// Put the redirect sections we snapshotted before the strip back into GConfig
		// so the bootstrap cache we are about to write round-trips them. Cached-start
		// runs then load a config that still has [CoreRedirects], letting their
		// InitUObject register the redirects exactly as a cold start does. Without
		// this, cached runs miss the redirects and produce non-deterministic output.
		const int32 Restored = RestoreCoreRedirectSections();
		UE_LOGFMT(LogUnrealAssetStringify, Display,
			"Re-injected {EntryCount} CoreRedirect entries into the bootstrap cache for deterministic resolution",
			Restored);
		// Concurrently launched processes can all reach here (each found no cache at
		// startup), so write to a process-unique temp file and rename it into place --
		// the cache can then never be observed torn. A loser's rename fails harmlessly
		// and its temp copy is deleted.
		const FString BootstrapFilename = GetIniBootstrapFilename();
		const FString BootstrapTempFilename = FString::Printf(
			TEXT("%s.tmp-%u"), *BootstrapFilename, FPlatformProcess::GetCurrentProcessId());
		GConfig->SaveCurrentStateForBootstrap(*BootstrapTempFilename);
		if(!IFileManager::Get().Move(
			*BootstrapFilename, *BootstrapTempFilename,
			/*Replace*/ true, /*EvenIfReadOnly*/ false, /*Attributes*/ false, /*bDoNotRetryOrError*/ true))
		{
			IFileManager::Get().Delete(*BootstrapTempFilename, /*RequireExists*/ false, /*EvenIfReadOnly*/ false, /*Quiet*/ true);
		}
	}

	FUnrealAssetStringifyArgs Args;
	if(!FUnrealAssetStringifyArgs::ParseArgs(ArgC, ArgV, Args))
	{
		PrintUsage();
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Failed to parse arguments");
		return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
	}

	// These are initialized lazily, but with no other modules loaded 
	// they won't be initialized at all
	FDelegateProperty::StaticClass();
	FSoftClassProperty::StaticClass();
	FInt8Property::StaticClass();
	FInt16Property::StaticClass();
	FLazyObjectProperty::StaticClass();
	FMulticastDelegateProperty::StaticClass();
	FMulticastInlineDelegateProperty::StaticClass();
	FMulticastSparseDelegateProperty::StaticClass();
	FFieldPathProperty::StaticClass();

	if(Args.bDaemon)
	{
		return FUnrealAssetStringifyArgs::RunDaemon(Args);
	}
	if(!Args.BatchFile.IsEmpty())
	{
		return FUnrealAssetStringifyArgs::RunBatch(Args);
	}
	return FUnrealAssetStringifyArgs::StringifyFile(Args.Filename, Args);
}
