// Copyright Epic Games, Inc. All Rights Reserved.

#include "DumpAssetCommandlet.h"

#include "Containers/Set.h"
#include "HAL/FileManager.h"
#include "IO/IoHash.h"
#include "JsonObjectGraph/Stringify.h"
#include "Logging/LogMacros.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Runtime/AssetRegistry/Internal/AssetRegistry/PackageReader.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/ObjectResource.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

DEFINE_LOG_CATEGORY_STATIC(LogDumpAssetCommandlet, Log, All);

namespace UE::DumpAsset
{
	// Accept either a long package/object path (/Game/Foo/Bar[.Bar]) or a filesystem path to 
	// a .uasset/.umap, and produce the long package name.
	static bool ResolveAssetToPackageName(const FString& Input, FString& OutLongPackageName)
	{
		const FString AsPackageName = FPackageName::ObjectPathToPackageName(Input);
		if (FPackageName::IsValidLongPackageName(AsPackageName))
		{
			OutLongPackageName = AsPackageName;
			return true;
		}
		// Validate TryConvertFilenameToLongPackageName returned a valid package name - a unix style file path
		// would return true when no mount matches
		if (FPackageName::TryConvertFilenameToLongPackageName(Input, OutLongPackageName)
			&& FPackageName::IsValidLongPackageName(OutLongPackageName))
		{
			return true;
		}
		OutLongPackageName.Empty();
		return false;
	}

	// Crack the asset's own import table and pre-load every /Script/<Module> it directly references. Needed 
	// when the host (e.g. UnrealConsole) only loads a small subset of modules for startup speed. We only inspect the
	// root package, not transitive refs — if we hit a case where a transitive package needs a module of its own, 
	// expand this to BFS later (either with AR if we know it's valid, or uasset-cracking open search)
	static void PreloadDirectScriptModules(const FString& LongPackageName)
	{
		FString PackageFilename;
		if (!FPackageName::DoesPackageExist(LongPackageName, &PackageFilename))
		{
			return;
		}
		FPackageReader Reader;
		if (!Reader.OpenPackageFile(PackageFilename))
		{
			return;
		}
		TArray<FObjectImport> Imports;
		if (!Reader.GetImports(Imports))
		{
			return;
		}

		TSet<FName> Modules;
		static const FString ScriptPrefix(TEXT("/Script/"));
		auto Collect = [&Modules](FName N)
		{
			if (N.IsNone()) return;
			const FString S = N.ToString();
			if (S.StartsWith(ScriptPrefix))
			{
				Modules.Add(FName(*S.RightChop(ScriptPrefix.Len())));
			}
		};
		for (const FObjectImport& Import : Imports)
		{
			Collect(Import.ObjectName);
			Collect(Import.ClassPackage);
		}

		int32 Loaded = 0;
		for (FName ModuleName : Modules)
		{
			if (FModuleManager::Get().IsModuleLoaded(ModuleName))
			{
				continue;
			}
			if (FModuleManager::Get().LoadModule(ModuleName))
			{
				++Loaded;
			}
		}
		if (Loaded > 0)
		{
			UE_LOGF(LogDumpAssetCommandlet, Display,
				"Pre-loaded %d /Script/ module(s) referenced by %ls", Loaded, *LongPackageName);
		}
	}

	// Read package-header fields (file version, custom versions, GUIDs, hash, size,
	// counts) via FPackageReader and emit them as a compact JSON object. Caller
	// injects this as a sibling of __PackageSummary in the Stringify output.
	// Returns empty string on any read failure. Emits UTF-8 to match the rest
	// of the dump pipeline and avoid TCHAR↔UTF-8 round-trips on the big buffer.
	static FUtf8String BuildPackageFileJson(const FString& LongPackageName)
	{
		FString PackageFilename;
		if (!FPackageName::DoesPackageExist(LongPackageName, &PackageFilename))
		{
			return FUtf8String();
		}
		FPackageReader Reader;
		if (!Reader.OpenPackageFile(PackageFilename))
		{
			return FUtf8String();
		}
		const FPackageFileSummary& Summary = Reader.GetPackageFileSummary();
		const int64 DiskSize = IFileManager::Get().FileSize(*PackageFilename);

		FUtf8String Out;
		// InitialIndent=1 so this object's children sit at two tabs (matching the
		// nesting depth at which we splice the block — one level inside the
		// document's outer braces).
		TSharedRef<TJsonWriter<UTF8CHAR>> Writer = TJsonWriterFactory<UTF8CHAR>::Create(&Out, /*InitialIndent*/ 1);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("Filename"), PackageFilename);
		Writer->WriteValue(TEXT("FileVersionUE"), (int64)Summary.GetFileVersionUE().ToValue());
		Writer->WriteValue(TEXT("FileVersionLicenseeUE"), Summary.GetFileVersionLicenseeUE());
		Writer->WriteValue(TEXT("PackageFlags"), (double)Summary.GetPackageFlags());
		Writer->WriteValue(TEXT("NameCount"), Summary.NameCount);
		Writer->WriteValue(TEXT("ImportCount"), Summary.ImportCount);
		Writer->WriteValue(TEXT("ExportCount"), Summary.ExportCount);
		Writer->WriteValue(TEXT("TotalHeaderSize"), Summary.TotalHeaderSize);
		Writer->WriteValue(TEXT("DiskSize"), DiskSize);
		Writer->WriteValue(TEXT("PersistentGuid"), Summary.PersistentGuid.ToString(EGuidFormats::Digits));
		Writer->WriteValue(TEXT("SavedHash"), LexToString(Summary.GetSavedHash()));
		Writer->WriteArrayStart(TEXT("CustomVersions"));
		for (const FCustomVersion& V : Summary.GetCustomVersionContainer().GetAllVersions())
		{
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("Key"), V.Key.ToString(EGuidFormats::Digits));
			Writer->WriteValue(TEXT("Version"), V.Version);
			Writer->WriteValue(TEXT("FriendlyName"), V.GetFriendlyName().ToString());
			Writer->WriteObjectEnd();
		}
		Writer->WriteArrayEnd();
		Writer->WriteObjectEnd();
		Writer->Close();
		return Out;
	}

	// Add a "__PackageFile": {...} field to the Stringify-produced JSON document.
	// Parses the json, adds the field, then converts back to string. The map
	// order can change; if the order of the asset dump were to matter, this
	// would have to inject with raw string manipulation.
	//
	// I/O is UTF-8 throughout to avoid TCHAR↔UTF-8 round-trips on the (often
	// multi-MB) Stringify buffer. The internal FJsonObject still holds
	// TCHAR-keyed values, so parsing/serializing still does an encoding
	// conversion under the hood — but it's pipelined with the parse/format
	// passes instead of being a separate full-buffer copy.
	static FUtf8String InjectPackageFileBlock(const FUtf8String& JsonIn, const FUtf8String& PackageFileJson)
	{
		if (PackageFileJson.IsEmpty()) { return JsonIn; }

		TSharedPtr<FJsonObject> Root;
		{
			const TSharedRef<TJsonReader<UTF8CHAR>> Reader = TJsonReaderFactory<UTF8CHAR>::Create(JsonIn);
			if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
			{
				UE_LOGF(LogDumpAssetCommandlet, Warning,
					"Could not parse Stringify output to inject __PackageFile; returning unmodified.");
				return JsonIn;
			}
		}

		TSharedPtr<FJsonObject> PackageFileObj;
		{
			const TSharedRef<TJsonReader<UTF8CHAR>> Reader = TJsonReaderFactory<UTF8CHAR>::Create(PackageFileJson);
			if (!FJsonSerializer::Deserialize(Reader, PackageFileObj) || !PackageFileObj.IsValid())
			{
				UE_LOGF(LogDumpAssetCommandlet, Warning,
					"Could not parse __PackageFile block; returning unmodified Stringify output.");
				return JsonIn;
			}
		}

		Root->SetObjectField(TEXT("__PackageFile"), PackageFileObj);

		FUtf8String Out;
		const TSharedRef<TJsonWriter<UTF8CHAR>> Writer = TJsonWriterFactory<UTF8CHAR>::Create(&Out);
		FJsonSerializer::Serialize(Root.ToSharedRef(), Writer);
		return Out;
	}

	static FString MakeDefaultOutputPath(const FString& LongPackageName)
	{
		// /Game/Foo/Bar -> Game_Foo_Bar.json under <ProjectSaved>/DumpAsset/.
		// Input is always a long PACKAGE name (no .Object suffix) because
		// callers funnel through ResolveAssetToPackageName, which strips it
		// via FPackageName::ObjectPathToPackageName. So we only need to
		// replace path separators; there's never a '.' to worry about here.
		FString Sanitized = LongPackageName;
		Sanitized.ReplaceCharInline(TEXT('/'), TEXT('_'));
		while (Sanitized.StartsWith(TEXT("_")))
		{
			Sanitized.RightChopInline(1);
		}
		return FPaths::ProjectSavedDir() / TEXT("DumpAsset") / (Sanitized + TEXT(".json"));
	}
}

int32 UDumpAssetCommandlet::Main(const FString& Params)
{
	const TCHAR* Cmd = *Params;

	FString AssetArg;
	if (!FParse::Value(Cmd, TEXT("AssetPath="), AssetArg)
		&& !FParse::Value(Cmd, TEXT("Asset="), AssetArg))
	{
		UE_LOG(LogDumpAssetCommandlet, Error,
			TEXT("Missing -AssetPath=<filesystem path to .uasset or /Game/... package path>"));
		return 1;
	}

	FString PackageName;
	if (!UE::DumpAsset::ResolveAssetToPackageName(AssetArg, PackageName))
	{
		UE_LOGF(LogDumpAssetCommandlet, Error, "Could not resolve asset path: %ls", *AssetArg);
		return 1;
	}

	UE::DumpAsset::PreloadDirectScriptModules(PackageName);

	UE_LOGF(LogDumpAssetCommandlet, Display, "Loading package: %ls", *PackageName);
	UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_None);
	if (!Package)
	{
		UE_LOGF(LogDumpAssetCommandlet, Error, "Failed to load package: %ls", *PackageName);
		return 1;
	}

	// Collect top-level objects (direct children of the package). Stringify will
	// follow owned subobjects from there. Pass EGetObjectsFlags::None explicitly
	// — ForEachObjectWithOuter defaults to IncludeNestedObjects, which would
	// iterate every transitive child only to be discarded by a filter. None
	// gives us exactly the direct children with no post-filtering needed.
	TArray<const UObject*> RootObjects;
	ForEachObjectWithOuter(Package, [&RootObjects](UObject* Obj)
	{
		RootObjects.Add(Obj);
	}, EGetObjectsFlags::None);

	if (RootObjects.Num() == 0)
	{
		UE_LOGF(LogDumpAssetCommandlet, Warning, "Package %ls contained no objects", *PackageName);
		return 1;
	}

	FJsonStringifyOptions Options;
	// Defaults aim for "human/Claude-readable dump of every property":
	//   - DisableDeltaEncoding: emit every property, not just deltas vs the CDO.
	//   - DisableNativeSerializers: skip the __SerialData blocks. Those hold each
	//     class's native UObject::Serialize() output (compiled bytecode, body-setup
	//     blobs, etc.) as opaque base64/typed-primitive streams. They quadruple
	//     output size and aren't useful for inspection.
	//   - editor-only data IS kept (that's where graphs like UMaterial live).
	Options.Flags |= EJsonStringifyFlags::DisableDeltaEncoding;
	Options.Flags |= EJsonStringifyFlags::DisableNativeSerializers;
	if (FParse::Param(Cmd, TEXT("DeltaEncode")))
	{
		Options.Flags &= ~EJsonStringifyFlags::DisableDeltaEncoding;
	}
	if (FParse::Param(Cmd, TEXT("IncludeNativeSerializers")))
	{
		Options.Flags &= ~EJsonStringifyFlags::DisableNativeSerializers;
	}
	if (FParse::Param(Cmd, TEXT("FilterEditorOnly")))
	{
		Options.Flags |= EJsonStringifyFlags::FilterEditorOnlyData;
	}

	FUtf8String FinalJson = UE::JsonObjectGraph::Stringify(RootObjects, Options);

	// Inject a `__PackageFile` block carrying header info that's invisible to
	// the JsonObjectGraph view (file version, custom-version friendly names,
	// PersistentGuid, saved hash, disk size, import/export/name counts) —
	// unless -SkipPackageFile is set. Bulk callers iterating over many
	// packages who only need the property graph can pass that to avoid the
	// FPackageReader open + JSON parse/serialize round-trip per dump.
	if (!FParse::Param(Cmd, TEXT("SkipPackageFile")))
	{
		const FUtf8String PackageFileJson = UE::DumpAsset::BuildPackageFileJson(PackageName);
		FinalJson = UE::DumpAsset::InjectPackageFileBlock(FinalJson, PackageFileJson);
	}

	// -stdout: emit the JSON through the engine log pipeline instead of writing
	// a .json file, breaking up per line to overcome internal buffer limits for large outputs
	if (FParse::Param(Cmd, TEXT("stdout")))
	{
		const FString WholeJson(FUtf8StringView((const UTF8CHAR*)FinalJson.GetCharArray().GetData(), FinalJson.Len()));
		TArray<FString> Lines;
		WholeJson.ParseIntoArrayLines(Lines, /*CullEmpty*/ false);
		for (const FString& Line : Lines)
		{
			UE_LOG(LogDumpAssetCommandlet, Display, TEXT("%s"), *Line);
		}
		return 0;
	}

	FString OutPath;
	if (!FParse::Value(Cmd, TEXT("Out="), OutPath))
	{
		OutPath = UE::DumpAsset::MakeDefaultOutputPath(PackageName);
	}

	// CreateFileWriter doesn't create intermediate directories; the default
	// ProjectSaved/DumpAsset/ subdir won't exist on a clean Saved tree (first
	// invocation after a wipe/clone), so make it explicitly here.
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(OutPath), /*Tree*/ true);
	TUniquePtr<FArchive> Writer(IFileManager::Get().CreateFileWriter(*OutPath));
	if (!Writer)
	{
		UE_LOGF(LogDumpAssetCommandlet, Error, "Could not open %ls for writing", *OutPath);
		return 1;
	}
	// FinalJson is already UTF-8 bytes — write them straight to disk.
	Writer->Serialize((void*)FinalJson.GetCharArray().GetData(), FinalJson.Len());
	const bool bWriteFailed = Writer->IsError();
	const bool bCloseFailed = !Writer->Close();
	if (bWriteFailed || bCloseFailed)
	{
		// Disk full, permission denied, or any other I/O error during the
		// write. Surface it instead of returning success with a truncated
		// file, and delete the partial output so callers (especially the
		// daemon) don't consume garbage thinking the dump succeeded.
		UE_LOGF(LogDumpAssetCommandlet, Error,
			"Write failed for %ls (serialize_error=%d close_error=%d)",
			*OutPath, bWriteFailed ? 1 : 0, bCloseFailed ? 1 : 0);
		IFileManager::Get().Delete(*OutPath);
		return 1;
	}

	UE_LOGF(LogDumpAssetCommandlet, Display, "Wrote %ls (%lld bytes)", *OutPath, IFileManager::Get().FileSize(*OutPath));
	return 0;
}
