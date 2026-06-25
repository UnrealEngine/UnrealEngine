// Copyright Epic Games, Inc. All Rights Reserved.

#include "JsonObjectGraph/Stringify.h"
#include "Dom/JsonObject.h"
#include "Logging/StructuredLog.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Class.h"
#include "UObject/GCObject.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/PropertyBagRepository.h"

#include "OutputDeviceStderr.h"

#include "RequiredProgramMainCPPInclude.h"

#include <stdio.h>

#if PLATFORM_WINDOWS
#include <io.h>
#include <fcntl.h>
#endif

DEFINE_LOG_CATEGORY_STATIC(LogUnrealAssetStringify, Log, All);

// These macros are not defined by UBT for an Engine program with bTreatAsEngineModule=true.
#define IMPLEMENT_ENCRYPTION_KEY_REGISTRATION()
#define IMPLEMENT_SIGNING_KEY_REGISTRATION()
IMPLEMENT_APPLICATION(UnrealAssetStringify, "UnrealAssetStringify");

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
	--batch=PATH       Process a batch of assets described by a JSON file.
	                   In batch mode FILE is not required. Each asset's JSON is
	                   streamed to stdout (one document per asset, in command order)
	                   unless saving is enabled via --save, the "Save" option, or a
	                   per-command "OutputJson". Command-line --save / --force apply
	                   to every command and combine with the JSON "Options".

Batch file format:
	{
	    "Options": { "Save": true, "Force": true },
	    "Commands": [
	        {"InputAsset": "D:\\foo\\bar.uasset", "OutputJson": "D:\\result\\bar_uas.json"}
	    ]
	}
	Options and per-command OutputJson are optional. With no save enabled, the
	stringified JSON for every command is written to stdout instead of to files.

Example:
	UnrealAssetStringify.exe "D:\Path\To\A.uasset"
	UnrealAssetStringify.exe --save "D:\Path\To\A.uasset"
	UnrealAssetStringify.exe --save="D:\Output\A.json" "D:\Path\To\A.uasset"
	UnrealAssetStringify.exe -s="D:\Output\A.json" -f "D:\Path\To\A.uasset"
	UnrealAssetStringify.exe --batch="D:\temp\batch.json")");
	UE_LOGFMT(LogUnrealAssetStringify, Display, "{0}", Usage);
}

namespace UE::Private
{
	bool TryInferPackageName(FStringView Filename, FString& OutResult);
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
		CouldNotWriteResultFile
	};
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
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Failed to infer package name: {0}", ErrorMessage);
	}
	return false;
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
	// batch mode:
	FString BatchFile;  // path to batch JSON; if set, Filename/bSave/SavePath are ignored
	// required inputs (single-file mode):
	FString Filename;

	static bool ParseArgs(int32 ArgC, TCHAR* const ArgV[], FUnrealAssetStringifyArgs& OutArgs);
	static int32 StringifyFile(FStringView Filename, const FUnrealAssetStringifyArgs& InArgs);
	static int32 RunBatch(const FUnrealAssetStringifyArgs& InArgs);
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
		else if(TryParseFlag(Arg, TEXT("--batch"), Value))
		{
			OutArgs.BatchFile = MoveTemp(Value);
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
	return !OutArgs.Filename.IsEmpty() || !OutArgs.BatchFile.IsEmpty();
}

int32 FUnrealAssetStringifyArgs::StringifyFile(FStringView Filename, const FUnrealAssetStringifyArgs& InArgs)
{
	FPackagePath PackagePath = FPackagePath::FromLocalPath(Filename);
	UPackage* Package = CreatePackage(*PackagePath.GetPackageName());
	check(Package);
	{
		if(!IFileManager::Get().FileExists(*FString(Filename)))
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error, "Could not find file: \"{0}\"", Filename);
			return (int32)UE::Private::EReturnCodes::MissingFile;
		}

		TRefCountPtr<FUObjectSerializeContext> LoadContext(FUObjectThreadContext::Get().GetSerializeContext());
		BeginLoad(LoadContext);
		FLinkerLoad* Linker = FLinkerLoad::CreateLinker(LoadContext, Package, PackagePath, LOAD_NoVerify|LOAD_DisableEngineVersionChecks);
		if(!Linker)
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error, "Could not read file as a uasset: {0}", Filename);
			return (int32)UE::Private::EReturnCodes::BadAsset;
		}
		if((Linker->Summary.GetPackageFlags() & PKG_Cooked) != 0)
		{
			// we can't load cooked packages yet because the cooked format is not interpretable
			// without the native code:
			UE_LOGFMT(LogUnrealAssetStringify, Warning, "Cannot load {0} because it has been cooked and does not have tagged data", Filename);
			return (int32)UE::Private::EReturnCodes::Success;
		}
		// GetPackageName isn't going to work for us, but we can rename the package to the one
		// stored in the asset, which will match user expectation:
		if(Linker->Summary.PackageName != FName())
		{
			Package->Rename(*Linker->Summary.PackageName);
		}
		else
		{
			// The package predates the inclusion of the packagename in the summary
			// lets try to infer a reasonable package name. It cannot efficiently
			// determine /Game/, so there will be quirks.
			FString InferredPackageName;
			if(UE::Private::TryInferPackageName(Filename, InferredPackageName))
			{
				Package->Rename(*InferredPackageName);
			}
			else
			{
				UE_LOGFMT(LogUnrealAssetStringify, Error, 
					"Cannot infer package name for {0} consider resaving the asset to add an explicit package name", Filename);
				return (int32)UE::Private::EReturnCodes::BadPackageName;
			}
		}
		check(Linker);
		Linker->LoadAllObjects(false);
		EndLoad(LoadContext);
	}

	FUtf8String Json = UE::JsonObjectGraph::Stringify(
		{Package}
	);
	if(Json.IsEmpty())
	{
		Json = "{}"; // This can happen for packages that have no objects, but are otherwise well formed...
	}

	// output, either to console or to a file:
	if(!InArgs.bSave)
	{
		// Emit the JSON on stdout only; diagnostics are routed to stderr.
		WriteJsonToStdout(Json);
	}
	else
	{
		FString DestinationFile;
		if(!InArgs.SavePath.IsEmpty())
		{
			// Explicit path supplied via --save=PATH or -s=PATH
			DestinationFile = InArgs.SavePath;
			FPaths::NormalizeFilename(DestinationFile);
		}
		else
		{
			// Default path: Saved/<package-path>_uas.json
			// _uas is a fingerprint for UnrealAssetStringify, .json is the extension
			//
			// The package was renamed above to the name recorded inside the asset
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

			DestinationFile =
				FPaths::ProjectSavedDir() +
				DestPackagePath +
				FString(TEXT("_uas.json"));
		}

		if(IFileManager::Get().FileExists(*DestinationFile) && !InArgs.bForce)
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error,
				"Output file already exists: {0} (use --force / -f to overwrite)", DestinationFile);
			return (int32)UE::Private::EReturnCodes::FileAlreadyExists;
		}

		TUniquePtr<FArchive> FileArchive(IFileManager::Get().CreateDebugFileWriter(*DestinationFile));
		if(!FileArchive) // failed to create a file
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error,
				"Failed to create result file {0}", DestinationFile);
			return (int32)UE::Private::EReturnCodes::CouldNotCreateResultFile;
		}

		FileArchive->Serialize((void*)Json.GetCharArray().GetData(), Json.GetCharArray().Num() - 1);
		if(FileArchive->IsError()) // error during writing, likely disk space
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error,
				"Failed to write result file {0}", DestinationFile);
			return (int32)UE::Private::EReturnCodes::CouldNotWriteResultFile;
		}
		UE_LOGFMT(LogUnrealAssetStringify, Display,
			"Wrote result file: {0}", DestinationFile);
	}
	return (int32)UE::Private::EReturnCodes::Success;
}

int32 FUnrealAssetStringifyArgs::RunBatch(const FUnrealAssetStringifyArgs& InArgs)
{
	// Object-array size at which we run a GC between assets. Comfortably under the 2M
	// gc.MaxObjectsInProgram cap (set in TSConfigReadyForUse) so a single large asset
	// loaded after the check still has headroom before hitting the hard ceiling.
	constexpr int32 UAS_GCObjectThreshold = 1500000;

	// Force the GC referencer singleton (UGCObjectReferencer) into existence now, while
	// no collection is running. A full engine boot creates it during init, but this
	// minimal PreInit-only program never does -- so the first CollectGarbage() would
	// otherwise lazily NewObject<> it *mid-collection*, tripping the
	// "Creating UObjects while Collecting Garbage is not allowed" assert. StaticInit is
	// idempotent (no-op once created), so calling it unconditionally here is safe.
	FGCObject::StaticInit();

	const FString& BatchFilePath = InArgs.BatchFile;
	FString JsonText;
	if(!FFileHelper::LoadFileToString(JsonText, *BatchFilePath))
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Could not read batch file: {0}", BatchFilePath);
		return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
	}

	TSharedPtr<FJsonObject> Root;
	TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
	if(!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Could not parse batch file as JSON: {0}", BatchFilePath);
		return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
	}

	// Options come from two places: the command line (InArgs, e.g. --save / --force)
	// and the batch file's "Options" object. Either source can enable an option; the
	// command line can't switch one off that the JSON turned on (the OR below). This
	// keeps the batch file self-contained while still honoring command-line flags
	bool bForce = InArgs.bForce;
	bool bSave  = InArgs.bSave;
	const TSharedPtr<FJsonObject>* OptionsObj;
	if(Root->TryGetObjectField(TEXT("Options"), OptionsObj))
	{
		bool bOpt = false;
		if((*OptionsObj)->TryGetBoolField(TEXT("Force"), bOpt)) { bForce |= bOpt; }
		if((*OptionsObj)->TryGetBoolField(TEXT("Save"), bOpt))  { bSave  |= bOpt; }
	}

	// Read the commands array
	const TArray<TSharedPtr<FJsonValue>>* CommandsArray;
	if(!Root->TryGetArrayField(TEXT("Commands"), CommandsArray))
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Batch file missing \"Commands\" array: {0}", BatchFilePath);
		return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
	}

	int32 CommandIndex = 0;
	for(const TSharedPtr<FJsonValue>& CommandValue : *CommandsArray)
	{
		const TSharedPtr<FJsonObject>* CommandObj;
		if(!CommandValue->TryGetObject(CommandObj))
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error, "Command {0} is not a JSON object", CommandIndex);
			return (int32)UE::Private::EReturnCodes::BadCommandlineArgs;
		}

		FString InputAsset, OutputJson;
		if(!(*CommandObj)->TryGetStringField(TEXT("InputAsset"), InputAsset))
		{
			UE_LOGFMT(LogUnrealAssetStringify, Error,
				"Command {0} missing \"InputAsset\" field", CommandIndex);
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
		UE_LOGFMT(LogUnrealAssetStringify, Display, "Stringified '{1}' (result {0})", Ret, CommandArgs.Filename);

		// Filter the created objects into the UPackages and type objects (UField) we
		// move aside below. Two-pass to avoid mutating the array while iterating it
		// (Rename changes the object's registered FName).
		TArray<UPackage*> NewPackages;
		TArray<UField*> NewTypes;
		for(const UObjectBase* Created : Collector.Created)
		{
			// Created pointers are stable: nothing has been GC'd since the listener
			// fired (GC, if any, happens at the end of this iteration).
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

		// Move aside the packages first (path-level isolation, as before).
		for(int32 DiscardIdx = 0; DiscardIdx < NewPackages.Num(); ++DiscardIdx)
		{
			NewPackages[DiscardIdx]->Rename(
				*FString::Printf(TEXT("/Temp/UAS_Discarded_%d_%d"), CommandIndex, DiscardIdx),
				nullptr,
				REN_DontCreateRedirectors | REN_NonTransactional);
		}

		// Rename placeholder types aside:
		for(int32 DiscardIdx = 0; DiscardIdx < NewTypes.Num(); ++DiscardIdx)
		{
			NewTypes[DiscardIdx]->Rename(
				*FString::Printf(TEXT("UAS_DiscardedType_%d_%d"), CommandIndex, DiscardIdx),
				nullptr,
				REN_DontCreateRedirectors | REN_NonTransactional);
		}

		// And purge the ido cache.. don't want IDOs being picked up across assets
		// as it can change property order:
		UE::PurgeInstanceDataObjectTypeCaches();

		// Low-frequency GC to bound the object array on very large batches:
		if(GUObjectArray.GetObjectArrayNum() > UAS_GCObjectThreshold)
		{
			CollectGarbage(RF_NoFlags);

			// FPropertyBagRepository seems to not be gc safe, manualy purge:
			UE::FPropertyBagRepository::Get().PurgeAllAssociations();
		}

		if(Ret != (int32)UE::Private::EReturnCodes::Success)
		{
			// Treat it as a soft failure so we can continue on with the batch
			// crashes obviously will force the caller to retry or skip - but 
			// failures to write files are harmless:
			UE_LOGFMT(LogUnrealAssetStringify, Warning,
				"Command {0} ({1}) failed with code {2}; continuing with next asset.",
				CommandIndex, CommandArgs.Filename, Ret);
		}
		++CommandIndex;
	}

	UE_LOGFMT(LogUnrealAssetStringify, Display, "Batch complete: {0} asset(s) processed", CommandIndex);
	return (int32)UE::Private::EReturnCodes::Success;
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
		const FConfigSection* Section = GConfig->GetSection(TEXT("CoreRedirects"), false, IniName);
		if(!Section)
		{
			continue;
		}
		TMap<FString, TArray<FString>>& Keys = GSavedCoreRedirectSections.FindOrAdd(IniName);
		for(FConfigSection::TConstIterator It(*Section); It; ++It)
		{
			Keys.FindOrAdd(It.Key().ToString()).Add(It.Value().GetValue());
			++Total;
		}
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
	static bool bVersionStringInialized = false;
	if(!bVersionStringInialized)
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
#endif

	// Route all engine log/diagnostic output to stderr, keeping stdout clean for
	// the JSON we emit. Added before PreInit so engine init logs are captured too.
	GLog->AddOutputDevice(new FStderrOutput());

	ON_SCOPE_EXIT
	{ 
		FIoDispatcher::Shutdown(); 
		LLM(FLowLevelMemTracker::Get().UpdateStatsPerFrame());
		RequestEngineExit(TEXT("Exiting"));
		FEngineLoop::AppPreExit();
		FModuleManager::Get().UnloadModulesAtShutdown();
		FEngineLoop::AppExit();
	};

	// Ini boot strap is a fairly critical optimization for standalone programs
	// without this large multiprocess workloads will be much slower, which 
	// inhibits testing:
	FString IniBootStrap = GetIniBootstrap();

	// silence some logs - LogEnum support could be improved,
	// NoPreviewPlatforms is a config optimization
	FString InitCommandLine = 
		TEXT(" -NODEFAULTLOG -LogCmds=\"LogConfig warning, LogLinker error, LogStreaming error, LogUObjectGlobals error, LogEnum error, LogExit error, LogTrace warning, LogCore warning\" -NoPreviewPlatforms") +
		IniBootStrap;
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
			"Snapshotted {0} CoreRedirect entries across {1} ini(s) for bootstrap round-trip",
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
	GAllowUnversionedContentInEditor = true;
	GAllowCookedDataInEditorBuilds = true;
	FScopedAllowAbstractClassAllocation AllowAbstract; // mostly for UMulticastDelegateProperty

	if (int32 Ret = GEngineLoop.PreInit(*InitCommandLine))
	{
		UE_LOGFMT(LogUnrealAssetStringify, Error, "Failed to PreInit");
		return Ret;
	}

	if(IniBootStrap.IsEmpty())
	{
		// Put the redirect sections we snapshotted before the strip back into GConfig
		// so the bootstrap cache we are about to write round-trips them. Cached-start
		// runs then load a config that still has [CoreRedirects], letting their
		// InitUObject register the redirects exactly as a cold start does. Without
		// this, cached runs miss the redirects and produce non-deterministic output.
		const int32 Restored = RestoreCoreRedirectSections();
		UE_LOGFMT(LogUnrealAssetStringify, Display,
			"Re-injected {0} CoreRedirect entries into the bootstrap cache for deterministic resolution",
			Restored);
		GConfig->SaveCurrentStateForBootstrap(*GetIniBootstrapFilename());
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

	if(!Args.BatchFile.IsEmpty())
	{
		return FUnrealAssetStringifyArgs::RunBatch(Args);
	}
	return FUnrealAssetStringifyArgs::StringifyFile(Args.Filename, Args);
}
