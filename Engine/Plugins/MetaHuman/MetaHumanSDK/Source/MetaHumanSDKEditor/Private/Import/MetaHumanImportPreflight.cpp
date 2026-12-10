// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Import/MetaHumanImportPreflight.h"

#include "Import/MetaHumanImport.h"
#include "Import/MetaHumanImportLayout.h"
#include "MetaHumanAssetReport.h"
#include "MetaHumanSDKEditor.h"
#include "MetaHumanTypes.h"
#include "MetaHumanTypesEditor.h"

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "AssetRegistry/PackageReader.h"
#include "Dialog/SCustomDialog.h"
#include "Dom/JsonObject.h"
#include "FileUtilities/ZipArchiveReader.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformFileManager.h"
#include "Logging/StructuredLog.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/MemoryReader.h"
#include "UObject/Class.h"
#include "UObject/CoreRedirects.h"
#include "UObject/ObjectResource.h"
#include "UObject/ObjectVersion.h"
#include "UObject/Package.h"
#include "UObject/PackageFileSummary.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MetaHumanImportPreflight"

namespace UE::MetaHuman
{
namespace
{
constexpr int32 MaxFiles = 65536;
constexpr int64 MaxArchiveBytes = 8ll * 1024 * 1024 * 1024;
constexpr int32 MaxJsonBytes = 4 * 1024 * 1024;

bool Fail(UMetaHumanAssetReport* Report, const FText& Message)
{
	if (Report)
	{
		Report->AddError({FText::Format(LOCTEXT("PreflightBlocked", "The package could not be approved for import. No further import operations will be performed.\nDiagnostic: {0}"), Message)});
	}
	UE_LOGFMT(LogMetaHumanSDK, Error, "MetaHuman archive preflight: {Reason}", ("Reason", Message.ToString()));
	return false;
}

bool ValidateJsonTokens(const FString& Text)
{
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	TArray<TSet<FString>> ObjectKeys;
	TArray<bool> IsObject;
	EJsonNotation Notation;
	int32 Tokens = 0;
	while (Reader->ReadNext(Notation))
	{
		if (Notation == EJsonNotation::Error || ++Tokens > MaxFiles * 16)
		{
			return false;
		}
		const bool bEnd = Notation == EJsonNotation::ObjectEnd || Notation == EJsonNotation::ArrayEnd;
		if (!bEnd && !IsObject.IsEmpty() && IsObject.Last())
		{
			const FString Key = Reader->GetIdentifier().ToLower();
			if (Key.IsEmpty() || Key.Len() > 1024 || ObjectKeys.Last().Contains(Key))
			{
				return false;
			}
			ObjectKeys.Last().Add(Key);
		}
		if (Notation == EJsonNotation::ObjectStart || Notation == EJsonNotation::ArrayStart)
		{
			if (IsObject.Num() >= 64)
			{
				return false;
			}
			IsObject.Add(Notation == EJsonNotation::ObjectStart);
			ObjectKeys.Emplace();
		}
		else if (bEnd)
		{
			if (IsObject.IsEmpty())
			{
				return false;
			}
			IsObject.Pop();
			ObjectKeys.Pop();
		}
	}
	return Tokens > 0 && IsObject.IsEmpty() && Reader->GetErrorMessage().IsEmpty();
}

TSharedPtr<FJsonValue> Field(const FJsonObject& Object, const TCHAR* Name)
{
	TSharedPtr<FJsonValue> Result;
	for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Pair : Object.Values)
	{
		if (FString(Pair.Key.ToView()).Equals(Name, ESearchCase::IgnoreCase))
		{
			if (Result)
			{
				return nullptr;
			}
			Result = Pair.Value;
		}
	}
	return Result;
}

bool StringField(const FJsonObject& Object, const TCHAR* Name, FString& OutString)
{
	const TSharedPtr<FJsonValue> Value = Field(Object, Name);
	return Value && Value->Type == EJson::String && Value->TryGetString(OutString) && OutString.Len() <= 1024;
}

const TArray<TSharedPtr<FJsonValue>>* ArrayField(const FJsonObject& Object, const TCHAR* Name)
{
	const TSharedPtr<FJsonValue> Value = Field(Object, Name);
	const TArray<TSharedPtr<FJsonValue>>* Result = nullptr;
	return Value && Value->TryGetArray(Result) ? Result : nullptr;
}

/** A package under any mounted content root, which includes content plugins and UEFN projects as well as /Game. */
bool IsValidContentPackagePath(const FString& Path)
{
	FString Root;
	FString Folder;
	FString Leaf;
	// Package paths become FNames, which fail fatally at NAME_SIZE characters.
	return Path.Len() < NAME_SIZE && FPackageName::IsValidLongPackageName(Path)
		&& !FPackageName::IsScriptPackage(Path) && !FPackageName::IsMemoryPackage(Path)
		&& FPackageName::SplitLongPackageName(Path, Root, Folder, Leaf)
		&& ImportPolicy::IsSafeRelativePath(Folder + Leaf);
}

/**
 * Source packages name where the exporting project kept the assets, and become package redirects while the import
 * runs. UMetaHumanAssetManager::CreateArchive only packages /Game content, so anything else would let an archive
 * redirect engine or plugin packages.
 */
bool IsValidSourcePackagePath(const FString& Path)
{
	return Path.StartsWith(TEXT("/Game/"), ESearchCase::CaseSensitive) && IsValidContentPackagePath(Path);
}

bool ContainsOnlyDecimalDigits(const FString& Value)
{
	for (TCHAR Character : Value)
	{
		if (Character < TEXT('0') || Character > TEXT('9'))
		{
			return false;
		}
	}
	return !Value.IsEmpty();
}

/** Registry record of a bundled asset, read from the package header. */
struct FBundledAsset
{
	FString ObjectPath;
	FString ClassPath;
	TMap<FName, FString> Tags;
};

/** Import or export of a bundled package. SuperPath is empty for imports and for exports without a serialized superclass. */
struct FBundledObject
{
	FString ObjectPath;
	FString ClassPath;
	FString SuperPath;
};

/** Header tables of a bundled package, read without creating any of its objects. */
struct FBundledPackageInfo
{
	uint32 PackageFlags = 0;
	TArray<FBundledAsset> Assets;
	TArray<FBundledObject> Imports;
	TArray<FBundledObject> Exports;
	TArray<FName> Names;
	TArray<FName> SoftPackageReferences;
	TArray<FSoftObjectPath> SoftObjectPaths;
};

/** A bundled package and where the import will write it. */
struct FPlannedPackage
{
	FString ArchivePath;
	FString SourcePackage;
	FString DestinationPackage;
	FString DestinationFile;
	/** The item that bundles this copy. Its imports are only redirected to packages that item bundles. */
	int32 ItemIndex = INDEX_NONE;
};

/** Reads a bundled package's header with the engine's package reader. Returns false with a diagnostic when it cannot be fully read. */
bool InspectBundledPackage(
	const TArray<uint8>& Bytes,
	const FString& LongPackageName,
	FBundledPackageInfo& OutInfo,
	FString& OutDiagnostic)
{
	FMemoryReader Archive(Bytes);
	FPackageReader Reader;
	FPackageReader::EOpenPackageResult OpenResult = FPackageReader::EOpenPackageResult::Success;
	if (!Reader.OpenPackageFile(&Archive, LongPackageName, &OpenResult))
	{
		OutDiagnostic = FString::Printf(TEXT("package header could not be read (%s)"), LexToString(OpenResult));
		return false;
	}
	// MetaHuman packages carry editor data, so they are never cooked, and the cooked asset registry reader assumes a
	// well-formed import table.
	if ((Reader.GetPackageFileSummary().GetPackageFlags() & PKG_FilterEditorOnly) != 0)
	{
		OutDiagnostic = TEXT("package is cooked");
		return false;
	}
	// FPackageReader reserves each table from its declared count after checking it against the package size with as
	// little as one byte per entry, and multiplies the soft object path count in 32 bits. Bound every table read here by
	// the smallest size its entries can be serialized in before any of them is read.
	const FPackageFileSummary& Summary = Reader.GetPackageFileSummary();
	const FPackageFileVersion FileVersion = Summary.GetFileVersionUE();
	const int64 MinSerializedSoftObjectPathBytes = FileVersion < VER_UE4_ADDED_SOFT_OBJECT_PATH ? 8
		: FileVersion < EUnrealEngineObjectUE5Version::FSOFTOBJECTPATH_REMOVE_ASSET_PATH_FNAMES ? 16 : 24;
	const TPair<int32, int64> Tables[] = {
		{Summary.NameCount, 4},
		{Summary.ImportCount, 28},
		{Summary.ExportCount, 32},
		{Summary.SoftPackageReferencesCount, 4},
		{Summary.SoftObjectPathsCount, MinSerializedSoftObjectPathBytes}
	};
	int64 MinTableBytes = 0;
	for (const TPair<int32, int64>& Table : Tables)
	{
		if (Table.Key < 0)
		{
			MinTableBytes = MAX_int64;
			break;
		}
		MinTableBytes += Table.Key * Table.Value;
	}
	if (MinTableBytes > Bytes.Num())
	{
		OutDiagnostic = TEXT("package table counts exceed the package size");
		return false;
	}
	TArray<FObjectImport> Imports;
	TArray<FObjectExport> Exports;
	if (!Reader.GetNames(OutInfo.Names) || !Reader.GetImports(Imports) || !Reader.GetExports(Exports)
		|| !Reader.GetSoftPackageReferenceList(OutInfo.SoftPackageReferences) || !Reader.GetSoftObjectPaths(OutInfo.SoftObjectPaths))
	{
		OutDiagnostic = TEXT("package tables could not be read");
		return false;
	}
	OutInfo.PackageFlags = Reader.GetPackageFileSummary().GetPackageFlags();

	auto GetResource = [&Imports, &Exports](FPackageIndex Index) -> const FObjectResource*
	{
		if (Index.IsImport() && Imports.IsValidIndex(Index.ToImport()))
		{
			return &Imports[Index.ToImport()];
		}
		if (Index.IsExport() && Exports.IsValidIndex(Index.ToExport()))
		{
			return &Exports[Index.ToExport()];
		}
		return nullptr;
	};
	// Builds Package.Object:SubObject paths by walking outers; rejects broken or cyclic chains.
	auto ResolvePath = [&GetResource, &LongPackageName](FPackageIndex Index, FString& OutPath) -> bool
	{
		OutPath.Reset();
		TArray<FName, TInlineAllocator<8>> Parts;
		bool bRootIsExport = false;
		for (int32 Depth = 0; !Index.IsNull(); ++Depth)
		{
			const FObjectResource* Object = GetResource(Index);
			if (!Object || Object->ObjectName.IsNone() || Depth >= 128)
			{
				return false;
			}
			Parts.Add(Object->ObjectName);
			bRootIsExport = Index.IsExport();
			Index = Object->OuterIndex;
		}
		if (bRootIsExport)
		{
			OutPath = LongPackageName;
		}
		for (int32 Part = Parts.Num() - 1; Part >= 0; --Part)
		{
			if (!OutPath.IsEmpty())
			{
				const int32 ObjectDepth = Parts.Num() - 1 - Part + (bRootIsExport ? 1 : 0);
				OutPath += ObjectDepth == 2 ? TEXT(':') : TEXT('.');
			}
			Parts[Part].AppendString(OutPath);
		}
		return true;
	};
	for (int32 Index = 0; Index < Imports.Num(); ++Index)
	{
		FBundledObject& Object = OutInfo.Imports.Emplace_GetRef();
		Object.ClassPath = Imports[Index].ClassPackage.ToString() + TEXT(".") + Imports[Index].ClassName.ToString();
		if (!ResolvePath(FPackageIndex::FromImport(Index), Object.ObjectPath))
		{
			OutDiagnostic = TEXT("invalid import outer chain");
			return false;
		}
	}
	TSet<FString> AssetExportPaths;
	for (int32 Index = 0; Index < Exports.Num(); ++Index)
	{
		const FObjectExport& Export = Exports[Index];
		FBundledObject& Object = OutInfo.Exports.Emplace_GetRef();
		if (!ResolvePath(FPackageIndex::FromExport(Index), Object.ObjectPath) || !ResolvePath(Export.ClassIndex, Object.ClassPath)
			|| !ResolvePath(Export.SuperIndex, Object.SuperPath))
		{
			OutDiagnostic = TEXT("invalid export reference or outer chain");
			return false;
		}
		if (Export.ClassIndex.IsNull())
		{
			Object.ClassPath = TEXT("/Script/CoreUObject.Class");
		}
		if (Export.bIsAsset)
		{
			AssetExportPaths.Add(Object.ObjectPath);
		}
	}

	TArray<FAssetData*> AssetDataList;
	ON_SCOPE_EXIT
	{
		for (FAssetData* AssetData : AssetDataList)
		{
			delete AssetData;
		}
	};
	bool bCookedWithoutAssetData = false;
	if (!Reader.ReadAssetRegistryData(AssetDataList, bCookedWithoutAssetData) || bCookedWithoutAssetData)
	{
		OutDiagnostic = TEXT("package has no readable asset registry metadata");
		return false;
	}
	for (const FAssetData* AssetData : AssetDataList)
	{
		FBundledAsset& Asset = OutInfo.Assets.Emplace_GetRef();
		Asset.ObjectPath = AssetData->GetObjectPathString();
		Asset.ClassPath = AssetData->AssetClassPath.ToString();
		for (const TPair<FName, FString>& Tag : AssetData->TagsAndValues.CopyMap())
		{
			Asset.Tags.Add(Tag.Key, Tag.Value);
		}
		AssetExportPaths.Remove(Asset.ObjectPath);
	}
	// Classification reads the registry record of every asset, so an unrecorded asset export leaves it incomplete.
	if (!AssetExportPaths.IsEmpty())
	{
		OutDiagnostic = TEXT("an asset export has no registry metadata record");
		return false;
	}
	return true;
}

bool IsValidVersionString(const FString& Value)
{
	TArray<FString> Parts;
	Value.ParseIntoArray(Parts, TEXT("."), false);
	return Parts.Num() == 2 && !Parts[0].IsEmpty() && !Parts[1].IsEmpty()
		&& Parts[0].Len() <= 5 && Parts[1].Len() <= 5
		&& ContainsOnlyDecimalDigits(Parts[0]) && ContainsOnlyDecimalDigits(Parts[1])
		&& FCString::Atoi(*Parts[0]) <= 65535 && FCString::Atoi(*Parts[1]) <= 65535;
}

bool IsExecutableClass(const FString& Path)
{
	// A resolved class is judged by its ancestry, so data classes that live in a rig module, such as Control Rig shape
	// libraries, are not mistaken for rigs. Only a class that can't be resolved falls back to its name.
	if (const UClass* Class = FindObject<UClass>(nullptr, *Path))
	{
		for (const UClass* Ancestor = Class; Ancestor; Ancestor = Ancestor->GetSuperClass())
		{
			// Authored rig logic is bytecode, held by a rig Blueprint's generated class or a VM. Native rig classes, such as
			// the FK rig animation sequences evaluate through, only run engine code.
			const FString AncestorPath = Ancestor->GetPathName();
			if (AncestorPath.Contains(TEXT("Blueprint")) || AncestorPath.Contains(TEXT("GeneratedClass"))
				|| AncestorPath == TEXT("/Script/RigVM.RigVM")
				|| ImportPolicy::IsEditorExecutable(AncestorPath))
			{
				return true;
			}
		}
		return false;
	}
	return Path.Contains(TEXT("Blueprint")) || Path.Contains(TEXT("GeneratedClass"))
		|| Path.Contains(TEXT("RigVM")) || Path.Contains(TEXT("ControlRig"))
		|| ImportPolicy::IsEditorExecutable(Path);
}

}

namespace ImportPolicy
{
bool ParseManifestIdentity(const FJsonObject& Json, FImportManifest& OutManifest)
{
	FString Name;
	FText NameError;
	if (!StringField(Json, TEXT("name"), Name) || !ImportPolicy::IsSafeComponent(Name)
		|| Name.Contains(TEXT(".")) || !FName(*Name).IsValidObjectName(NameError))
	{
		return false;
	}
	OutManifest.Name = FName(Name);
	if (const TSharedPtr<FJsonValue> DetailsValue = Field(Json, TEXT("details")))
	{
		const TSharedPtr<FJsonObject>* Details = nullptr;
		if (!DetailsValue->TryGetObject(Details))
		{
			return false;
		}
		for (const TCHAR* Counter : {TEXT("numVirtualTextures"), TEXT("numSubstrateMaterials")})
		{
			if (const TSharedPtr<FJsonValue> Value = Field(**Details, Counter))
			{
				double Number = 0;
				if (!Value->TryGetNumber(Number) || Number < 0 || Number > MaxFiles || Number != FMath::FloorToDouble(Number))
				{
					return false;
				}
				if (FCString::Strcmp(Counter, TEXT("numVirtualTextures")) == 0)
				{
					OutManifest.Details.NumVirtualTextures = static_cast<int32>(Number);
				}
				else
				{
					OutManifest.Details.NumSubstrateMaterials = static_cast<int32>(Number);
				}
			}
		}
		if (Field(**Details, TEXT("platformsIncluded")) && !ArrayField(**Details, TEXT("platformsIncluded")))
		{
			return false;
		}
		if (const TArray<TSharedPtr<FJsonValue>>* Platforms = ArrayField(**Details, TEXT("platformsIncluded")))
		{
			// The exporter adds an entry for every Blueprint that records its export quality, so values can repeat.
			if (Platforms->Num() > MaxFiles)
			{
				return false;
			}
			for (const TSharedPtr<FJsonValue>& Value : *Platforms)
			{
				FString Platform;
				if (!Value->TryGetString(Platform))
				{
					return false;
				}
				const int64 EnumValue = StaticEnum<EMetaHumanQualityLevel>()->GetValueByNameString(Platform);
				if (EnumValue == INDEX_NONE || EnumValue == StaticEnum<EMetaHumanQualityLevel>()->GetMaxEnumValue())
				{
					return false;
				}
				OutManifest.Details.PlatformsIncluded.Add(static_cast<EMetaHumanQualityLevel>(EnumValue));
			}
		}
	}
	return true;
}

bool ParseManifest(const FJsonObject& Json, FImportManifest& OutManifest)
{
	FString Type;
	const TArray<TSharedPtr<FJsonValue>>* Dependencies = ArrayField(Json, TEXT("dependentPackages"));
	if (!ParseManifestIdentity(Json, OutManifest) || !StringField(Json, TEXT("assetType"), Type)
		|| !Dependencies || Dependencies->IsEmpty() || Dependencies->Num() > MaxFiles)
	{
		return false;
	}
	const FString Types[] = {TEXT("Character"), TEXT("CharacterAssembly"), TEXT("SkeletalClothing"), TEXT("OutfitClothing"), TEXT("Groom")};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Types); ++Index)
	{
		if (Type == Types[Index] || Type == TEXT("EMetaHumanAssetType::") + Types[Index])
		{
			OutManifest.AssetType = static_cast<EMetaHumanAssetType>(Index);
		}
	}
	if (OutManifest.AssetType == EMetaHumanAssetType::None)
	{
		return false;
	}
	TSet<FName> Seen;
	for (const TSharedPtr<FJsonValue>& Value : *Dependencies)
	{
		FString Package;
		if (!Value || Value->Type != EJson::String || !Value->TryGetString(Package) || !IsValidSourcePackagePath(Package) || Seen.Contains(FName(Package)))
		{
			return false;
		}
		Seen.Add(FName(Package));
		OutManifest.DependentPackages.Add(FName(Package));
	}
	if (const TSharedPtr<FJsonValue> RedirectValue = Field(Json, TEXT("packageRedirects")))
	{
		const TSharedPtr<FJsonObject>* Redirects = nullptr;
		if (!RedirectValue->TryGetObject(Redirects) || !Redirects || (*Redirects)->Values.Num() > MaxFiles)
		{
			return false;
		}
		for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Pair : (*Redirects)->Values)
		{
			FString Original;
			if (!ImportPolicy::IsSafeRelativePath(FString(Pair.Key.ToView())) || !Pair.Value->TryGetString(Original) || !IsValidSourcePackagePath(Original))
			{
				return false;
			}
			OutManifest.PackageRedirects.Add(FString(Pair.Key.ToView()), Original);
		}
	}
	return true;
}

TSharedPtr<FZipArchiveReader> OpenArchive(const FString& Filename)
{
	IFileHandle* Handle = FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Filename);
	if (!Handle)
	{
		return nullptr;
	}
	UE::FileUtilities::FZipArchiveReaderOptions Options;
	Options.MaxArchiveSize = MaxArchiveBytes;
	Options.MaxEntrySize = MAX_int32;
	Options.MaxTotalUncompressedSize = MaxArchiveBytes;
	Options.MaxEntries = MaxFiles;
	Options.bValidateEntries = true;
	return MakeShared<FZipArchiveReader>(Handle, Options);
}

TSharedPtr<FJsonObject> ReadJson(FZipArchiveReader& Archive, const FString& File)
{
	TArray<uint8> Bytes;
	if (!Archive.TryReadFile(File, Bytes) || Bytes.Num() > MaxJsonBytes)
	{
		return nullptr;
	}
	FString Text;
	FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
	if (!ValidateJsonTokens(Text))
	{
		return nullptr;
	}
	TSharedPtr<FJsonObject> Json;
	return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) ? Json : nullptr;
}

bool IsSafeComponent(const FString& Component)
{
	if (Component.IsEmpty() || Component.Len() > 255 || Component == TEXT(".") || Component == TEXT("..")
		|| Component.EndsWith(TEXT(".")) || Component.EndsWith(TEXT(" ")))
	{
		return false;
	}
	for (TCHAR Character : Component)
	{
		if (Character < 32 || Character == 127 || FString(TEXT("/\\:*?\"<>|")).Contains(FString::Chr(Character)))
		{
			return false;
		}
	}
	FString Stem = Component;
	int32 Dot;
	if (Stem.FindChar(TEXT('.'), Dot))
	{
		Stem.LeftInline(Dot);
	}
	Stem = Stem.ToUpper();
	if (Stem == TEXT("CON") || Stem == TEXT("PRN") || Stem == TEXT("AUX") || Stem == TEXT("NUL")
		|| Stem == TEXT("CONIN$") || Stem == TEXT("CONOUT$"))
	{
		return false;
	}
	return !(Stem.Len() == 4 && (Stem.StartsWith(TEXT("COM")) || Stem.StartsWith(TEXT("LPT")))
		&& (FChar::IsDigit(Stem[3]) || Stem[3] == 0x00b9 || Stem[3] == 0x00b2 || Stem[3] == 0x00b3));
}

bool IsSafeRelativePath(const FString& Path)
{
	if (Path.IsEmpty() || Path.Len() > 1024)
	{
		return false;
	}
	TArray<FString> Components;
	Path.ParseIntoArray(Components, TEXT("/"), false);
	for (const FString& Component : Components)
	{
		if (!IsSafeComponent(Component))
		{
			return false;
		}
	}
	return !Components.IsEmpty();
}

bool IsPermittedFile(const FString& Path, const FString& Name, bool bAssembly)
{
	if (!IsSafeRelativePath(Path))
	{
		return false;
	}
	if (Path.EndsWith(TEXT(".uasset"), ESearchCase::CaseSensitive))
	{
		return true;
	}
	// CreateArchive writes standalone editor packages; split/cooked sidecars are not part of this format.
	return bAssembly && (Path == Name / TEXT("VersionInfo.txt") || Path == TEXT("Common/VersionInfo.txt")
		|| Path == Name / TEXT("SourceAssets") / (Name + TEXT(".dna")));
}

TArray<FText> FindCapabilityWarnings(const FString& Package, const TArray<FName>& Names)
{
	TSet<FString> NameSet;
	for (FName Name : Names)
	{
		NameSet.Add(Name.ToString().ToLower());
	}
	TArray<FText> Warnings;
	struct FCapability
	{
		const TCHAR* Owner;
		const TCHAR* Function;
		FText Reason;
	};
	const FCapability Capabilities[] = {
		{TEXT("PythonScriptLibrary"), TEXT("ExecutePythonCommand"), LOCTEXT("PythonExecution", "Python execution")},
		{TEXT("PythonScriptLibrary"), TEXT("ExecutePythonCommandEx"), LOCTEXT("PythonExecution", "Python execution")},
		{nullptr, TEXT("K2Node_ExecutePythonScript"), LOCTEXT("PythonScriptNode", "Python script node")},
		{TEXT("PythonScriptLibrary"), TEXT("ExecutePythonScript"), LOCTEXT("PythonExecution", "Python execution")},
		{TEXT("PythonScriptLibrary"), TEXT("ForceEnablePythonAtRuntime"), LOCTEXT("PythonEnablement", "runtime Python enablement")},
		{TEXT("KismetSystemLibrary"), TEXT("ExecuteConsoleCommand"), LOCTEXT("ConsoleExecution", "console command execution")},
		{TEXT("KismetSystemLibrary"), TEXT("LaunchURL"), LOCTEXT("UrlLaunch", "URL launch")},
		{TEXT("BlueprintEditorLibrary"), TEXT("CreateBlueprintAssetWithParent"), LOCTEXT("BlueprintGeneration", "Blueprint generation")},
		{TEXT("AssetTools"), TEXT("CreateAsset"), LOCTEXT("AssetCreation", "asset creation")},
		{TEXT("AssetToolsHelpers"), TEXT("GetAssetTools"), LOCTEXT("AssetTools", "asset tools access")},
		{nullptr, TEXT("SaveStringToFile"), LOCTEXT("FileWriting", "file writing")},
		{nullptr, TEXT("SaveArrayToFile"), LOCTEXT("FileWriting", "file writing")},
		{TEXT("KismetSystemLibrary"), TEXT("LaunchExternalUrl"), LOCTEXT("UrlLaunch", "URL launch")},
		{TEXT("JsonBlueprintFunctionLibrary"), TEXT("ToFile"), LOCTEXT("JsonFileWriting", "JSON file writing")},
		{TEXT("JsonBlueprintFunctionLibrary"), TEXT("SaveJsonToFile"), LOCTEXT("JsonFileWriting", "JSON file writing")},
		{TEXT("BlueprintEditorLibrary"), TEXT("CompileBlueprint"), LOCTEXT("BlueprintCompilation", "Blueprint compilation")},
		{TEXT("BlueprintEditorLibrary"), TEXT("AddFunctionGraph"), LOCTEXT("BlueprintGeneration", "Blueprint generation")},
		{TEXT("BlueprintEditorLibrary"), TEXT("ReparentBlueprint"), LOCTEXT("BlueprintMutation", "Blueprint mutation")},
		{TEXT("AssetTools"), TEXT("CreateAssetAsync"), LOCTEXT("AssetCreation", "asset creation")},
		{TEXT("AssetTools"), TEXT("DuplicateAsset"), LOCTEXT("AssetCreation", "asset creation")},
		{TEXT("AssetTools"), TEXT("ImportAssetsAutomated"), LOCTEXT("AssetImport", "asset import")},
		{TEXT("AssetTools"), TEXT("ImportAssetTasks"), LOCTEXT("AssetImport", "asset import")},
		{nullptr, TEXT("RunBatch"), LOCTEXT("BatchExecution", "batch execution")}
	};
	for (const FCapability& Capability : Capabilities)
	{
		if (NameSet.Contains(FString(Capability.Function).ToLower())
			&& (!Capability.Owner || NameSet.Contains(FString(Capability.Owner).ToLower())))
		{
			const FText Warning = FText::Format(LOCTEXT("CapabilityReference", "{0}: {1} reference ({2})"), FText::FromString(Package), Capability.Reason, FText::FromString(Capability.Function));
			if (!Warnings.ContainsByPredicate([&Warning](const FText& ExistingWarning)
			{
				return ExistingWarning.ToString() == Warning.ToString();
			}))
			{
				Warnings.Add(Warning);
			}
		}
	}
	return Warnings;
}

bool IsBlockedStartupValue(const FString* Value)
{
	return Value && !Value->Equals(TEXT("False"), ESearchCase::IgnoreCase);
}

bool IsValidMetaHumanVersion(const FString& Value)
{
	// FMetaHumanVersion verifies exactly three sections, so anything else from an archive must be rejected first.
	TArray<FString> Parts;
	Value.ParseIntoArray(Parts, TEXT("."), false);
	return Parts.Num() == 3 && Algo::AllOf(Parts, [](const FString& Part)
	{
		return !Part.IsEmpty() && Part.Len() <= 5 && ContainsOnlyDecimalDigits(Part) && FCString::Atoi(*Part) <= 65535;
	});
}

bool IsEditorExecutable(const FString& ClassPath)
{
	return ClassPath.Contains(TEXT("EditorUtility")) || ClassPath.Contains(TEXT("Blutility"))
		|| ClassPath.Contains(TEXT("GlobalEditorUtilityBase")) || ClassPath.Contains(TEXT("EditorTutorial"))
		|| ClassPath.Contains(TEXT("ToolMenuEntryScript")) || ClassPath.Contains(TEXT("EditorScriptable"));
}
}

TConstArrayView<FValidatedImportItem> FValidatedImportPlan::GetItems() const
{
	return Items;
}

TSharedPtr<const FValidatedImportPlan> FValidatedImportPlan::Create(
	const TSharedPtr<FZipArchiveReader>& Archive,
	const FString& TargetRoot,
	bool bAcceptWarnings,
	UMetaHumanAssetReport* Report)
{
	if (!Archive || !Archive->IsValid())
	{
		Fail(Report, LOCTEXT("InvalidArchive", "Invalid or unsupported ZIP archive."));
		return nullptr;
	}
	TSharedPtr<FValidatedImportPlan> Plan(new FValidatedImportPlan());
	if (!Plan->Build(*Archive, TargetRoot, Report))
	{
		return nullptr;
	}
	if (!Plan->Warnings.IsEmpty())
	{
		const FText Message = FText::Format(
			LOCTEXT("CapabilityWarning", "The entire package was inspected without loading assets. Once imported, the following content can run code or change editor behavior:\n\n{0}"),
			FText::Join(FText::FromString(TEXT("\n")), Plan->Warnings));
		if (Report)
		{
			Report->AddWarning({Message});
		}
		if (!bAcceptWarnings)
		{
			bool bAccepted = false;
			if (!FApp::IsUnattended() && !UE::IsRunningUnattendedScript() && !IsRunningCommandlet() && FSlateApplication::IsInitialized())
			{
				const FText Prompt = FText::Format(LOCTEXT("CapabilityWarningPrompt", "{0}\n\nImport only if you trust its source. Continue?"), Message);
				TSharedRef<SCustomDialog> Dialog = SNew(SCustomDialog)
					.Title(LOCTEXT("CapabilityWarningTitle", "MetaHuman package capability warnings"))
					.Content()[SNew(STextBlock).Text(Prompt).WrapTextAt(800.0f)]
					.Buttons({
						SCustomDialog::FButton(LOCTEXT("ImportButton", "Import")),
						SCustomDialog::FButton(LOCTEXT("CancelButton", "Cancel"), FSimpleDelegate(), SCustomDialog::EButtonRole::Cancel).SetFocus()
					});
				Dialog->SetOnConfirmHotkeyPressed(FSimpleDelegate::CreateLambda([&Dialog]()
				{
					Dialog->RequestDestroyWindow();
				}));
				bAccepted = Dialog->ShowModal(1) == 0;
			}
			if (!bAccepted)
			{
				Fail(Report, LOCTEXT("CapabilityWarningsNotAccepted", "Import canceled: capability warnings require explicit acceptance."));
				return nullptr;
			}
		}
	}
	return Plan;
}

bool FValidatedImportPlan::Build(FZipArchiveReader& Archive, const FString& TargetRoot, UMetaHumanAssetReport* Report)
{
	const TArray<FString> Names = Archive.GetFileNames();
	if (Names.IsEmpty() || Names.Num() > MaxFiles)
	{
		return Fail(Report, LOCTEXT("ArchiveEntryCountOutOfBounds", "Archive entry count is outside the supported bounds."));
	}
	uint64 DeclaredBytes = 0;
	for (const UE::FileUtilities::FZipArchiveEntry& Entry : Archive.GetEntries())
	{
		const uint64 Limit = Entry.Name.EndsWith(TEXT(".json")) || Entry.Name.EndsWith(TEXT("VersionInfo.txt")) ? MaxJsonBytes : MAX_int32;
		if (Entry.UncompressedSize == 0 || Entry.UncompressedSize > Limit || Entry.UncompressedSize > MaxArchiveBytes - DeclaredBytes)
		{
			return Fail(Report, FText::Format(LOCTEXT("ArchiveEntrySizeOutOfBounds", "Archive entry is empty or exceeds supported size limits: {0}"), FText::FromString(Entry.Name)));
		}
		DeclaredBytes += Entry.UncompressedSize;
	}
	// Entries are only read when they are validated, so the archive is never held in memory as a whole.
	TSet<FString> Files;
	TSet<FString> Seen;
	for (const FString& Name : Names)
	{
		if (!ImportPolicy::IsSafeRelativePath(Name) || Seen.Contains(Name.ToLower()))
		{
			return Fail(Report, FText::Format(LOCTEXT("InvalidArchiveEntry", "Invalid or ambiguous archive entry: {0}"), FText::FromString(Name)));
		}
		Seen.Add(Name.ToLower());
		Files.Add(Name);
	}

	TArray<FString> Roots;
	TSet<FString> Accounted;
	if (Files.Contains(TEXT("ArchiveContents.json")))
	{
		const TSharedPtr<FJsonObject> Json = ImportPolicy::ReadJson(Archive, TEXT("ArchiveContents.json"));
		const TArray<TSharedPtr<FJsonValue>>* Values = Json ? ArrayField(*Json, TEXT("containedArchives")) : nullptr;
		if (!Values || Values->IsEmpty() || Values->Num() > 256)
		{
			return Fail(Report, LOCTEXT("InvalidArchiveListing", "Invalid multi-item archive listing."));
		}
		TSet<FString> SeenRoots;
		for (const TSharedPtr<FJsonValue>& Value : *Values)
		{
			FString Root;
			if (!Value->TryGetString(Root) || !ImportPolicy::IsSafeComponent(Root) || SeenRoots.Contains(Root.ToLower()))
			{
				return Fail(Report, LOCTEXT("InvalidArchiveItemRoot", "Invalid or repeated archive item root."));
			}
			SeenRoots.Add(Root.ToLower());
			Roots.Add(Root);
		}
		Accounted.Add(TEXT("ArchiveContents.json"));
		FImportManifest FabManifest;
		const TSharedPtr<FJsonObject> FabJson = ImportPolicy::ReadJson(Archive, TEXT("Manifest.json"));
		if (!FabJson || !ImportPolicy::ParseManifest(*FabJson, FabManifest))
		{
			return Fail(Report, LOCTEXT("InvalidCatalogManifest", "Invalid top-level catalog manifest."));
		}
		Accounted.Add(TEXT("Manifest.json"));
	}
	else
	{
		Roots.Add(TEXT(""));
	}
	// Destination -> source package of the first item that claimed it.
	TMap<FString, FString> DestinationClaims;
	TArray<FPlannedPackage> Packages;
	TArray<TSet<FName>> ItemSourcePackages;
	for (const FString& Root : Roots)
	{
		FValidatedImportItem Item;
		Item.FileRoot = Root;
		const TSharedPtr<FJsonObject> Json = ImportPolicy::ReadJson(Archive, Root / TEXT("Manifest.json"));
		if (!Json || !ImportPolicy::ParseManifest(*Json, Item.Manifest))
		{
			return Fail(Report, FText::Format(LOCTEXT("InvalidManifestFields", "Invalid required manifest fields in {0}"), FText::FromString(Root / TEXT("Manifest.json"))));
		}
		const bool bAssembly = Item.Manifest.AssetType == EMetaHumanAssetType::CharacterAssembly;
		if (bAssembly && !FModuleManager::Get().IsModuleLoaded(TEXT("LiveLink")))
		{
			return Fail(Report, LOCTEXT("AssemblyPluginsNotLoaded", "MetaHuman Assemblies can not be imported without the Live Link plugin enabled. Open the Plugin Editor and enable the \"Live Link\" plugin to allow the import of this asset."));
		}
		if (Item.Manifest.AssetType == EMetaHumanAssetType::Character && !FModuleManager::Get().IsModuleLoaded(TEXT("MetaHumanCharacterEditor")))
		{
			return Fail(Report, LOCTEXT("CharacterPluginsNotLoaded", "MetaHuman Characters can not be imported without the MetaHuman Creator plugin enabled. Open the Plugin Editor and enable the \"MetaHuman Creator\" plugin to allow the import of this asset."));
		}
		if (Item.Manifest.AssetType == EMetaHumanAssetType::OutfitClothing && !FModuleManager::Get().IsModuleLoaded(TEXT("ChaosOutfitAssetEditor")))
		{
			return Fail(Report, LOCTEXT("OutfitPluginsNotLoaded", "Outfit Assets can not be imported without the Chaos Outfit Asset plugin enabled. Open the Plugin Editor and enable the \"Chaos Outfit Asset\" plugin to allow the import of this asset."));
		}
		const FString Name = Item.Manifest.Name.ToString();
		if (bAssembly && !Root.IsEmpty())
		{
			return Fail(Report, LOCTEXT("UnsupportedMultiItemAssembly", "Multi-item character assemblies are not supported by this format."));
		}
		// FMetaHumanPackageFactory and UMetaHumanAssetManager::ImportArchive import assemblies to the default MetaHumans
		// folder and asset groups to TargetRoot; ImportLayout then lays the files out exactly as the importer does.
		const FString SourceRoot = ImportLayout::GetArchiveSourceRootPath(Item.Manifest.AssetType, Item.Manifest.DependentPackages[0]);
		const FString CommonRoot = FMetaHumanImportDescription::DefaultDestinationPath / FImportPaths::CommonFolderName;
		const FString ItemTargetRoot = bAssembly
			? ImportLayout::GetCharactersRootPath(
				FMetaHumanImportDescription::DefaultDestinationPath,
				ImportLayout::GetArchiveQualityLevel(Item.Manifest.Details))
			: TargetRoot;
		if (!IsValidContentPackagePath(ItemTargetRoot / TEXT("Validation"))
			|| (bAssembly && !IsValidContentPackagePath(CommonRoot / TEXT("Validation")))
			|| !IsValidSourcePackagePath(SourceRoot / TEXT("Validation")))
		{
			return Fail(Report, LOCTEXT("InvalidImportRoots", "Import roots must be valid content package paths."));
		}
		// FImportPaths and MakeAssetGroupOperationPath are fatal for unmounted roots, which the checks above exclude.
		TOptional<FImportPaths> AssemblyPaths;
		TArray<FString> DestinationDirectories;
		if (bAssembly)
		{
			AssemblyPaths.Emplace(Name, SourceRoot, CommonRoot, ItemTargetRoot / Name);
			DestinationDirectories = {AssemblyPaths->DestinationCommonFilePath, AssemblyPaths->DestinationCharacterFilePath};
		}
		else
		{
			DestinationDirectories = {FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(ItemTargetRoot))};
		}
		const FString RootAssetName = bAssembly ? TEXT("BP_") + Name : Name;
		const FString ExpectedSourcePackage = bAssembly ? SourceRoot / Name / RootAssetName : SourceRoot / RootAssetName;
		// Compared as strings because a long root and name can together exceed what an FName holds.
		if (!Item.Manifest.DependentPackages[0].ToString().Equals(ExpectedSourcePackage, ESearchCase::IgnoreCase))
		{
			return Fail(Report, FText::Format(LOCTEXT("RootPackageMismatch", "The manifest name does not select its bundled root package: {0}"), FText::FromString(Name)));
		}
		const TSharedPtr<FJsonObject> Listing = ImportPolicy::ReadJson(Archive, Root / TEXT("FileList.json"));
		const TArray<TSharedPtr<FJsonValue>>* Entries = Listing ? ArrayField(*Listing, TEXT("files")) : nullptr;
		if (!Entries || Entries->IsEmpty() || Entries->Num() > MaxFiles)
		{
			return Fail(Report, FText::Format(LOCTEXT("InvalidFileListing", "Missing or invalid file listing for {0}"), FText::FromString(Name)));
		}
		Accounted.Add(Root / TEXT("Manifest.json"));
		Accounted.Add(Root / TEXT("FileList.json"));
		TSet<FName> ItemSources;
		TSet<FString> ItemDestinations;
		TSet<FString> ListedFiles;
		for (const TSharedPtr<FJsonValue>& Entry : *Entries)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FString Path;
			FString Version;
			if (!Entry->TryGetObject(Object) || !StringField(**Object, TEXT("path"), Path)
				|| !StringField(**Object, TEXT("version"), Version) || !IsValidVersionString(Version)
				|| !ImportPolicy::IsPermittedFile(Path, Name, bAssembly) || !Files.Contains(Root / Path)
				|| Accounted.Contains(Root / Path))
			{
				return Fail(Report, FText::Format(LOCTEXT("InvalidListedFile", "Invalid, repeated, missing, or unsupported listed file: {0}"), FText::FromString(Root / Path)));
			}
			if (FPaths::GetBaseFilename(Path).StartsWith(TEXT("WI_")) && !FModuleManager::Get().IsModuleLoaded(TEXT("MetaHumanCharacterEditor")))
			{
				return Fail(Report, LOCTEXT("WardrobeItemPluginsNotLoaded", "This package contains a MetaHuman Wardrobe Item and can not be imported without the MetaHuman Creator plugin enabled. Open the Plugin Editor and enable the \"MetaHuman Creator\" plugin to allow the import of this asset."));
			}
			if (bAssembly)
			{
				// FImportPaths sends Common files to the common folder and every other file to the character folder, dropping
				// the first folder of its path: CreateArchive writes dependencies beside the character, such as Hair/, that
				// way. A file outside any folder would map onto the character folder itself.
				if (!Path.Contains(TEXT("/")))
				{
					return Fail(Report, FText::Format(LOCTEXT("InvalidAssemblyFileRoot", "Assembly files must be inside a folder: {0}"), FText::FromString(Path)));
				}
			}
			const FAssetOperationPath Paths = bAssembly
				? ImportLayout::MakeOperationPath(*AssemblyPaths, Item.Manifest.PackageRedirects, Path)
				: ImportLayout::MakeAssetGroupOperationPath(SourceRoot, ItemTargetRoot, Item.Manifest.PackageRedirects, Path);
			FPlannedPackage Operation;
			Operation.ArchivePath = Root / Path;
			Operation.SourcePackage = Paths.SourcePackage;
			Operation.DestinationPackage = Paths.DestinationPackage;
			Operation.DestinationFile = FPaths::ConvertRelativePathToFull(Paths.DestinationFile);
			Operation.ItemIndex = Items.Num();
			// Items exported from one folder may each bundle the same sibling package. A shared destination is only
			// unambiguous when every claim names the same source package; the bytes are compared during inspection.
			const FString DestinationKey = Operation.DestinationFile.ToLower();
			const FString* Claim = DestinationClaims.Find(DestinationKey);
			const bool bContained = Algo::AnyOf(DestinationDirectories,
				[&Operation](const FString& Directory)
				{
					return FPaths::IsUnderDirectory(Operation.DestinationFile, Directory);
				});
			if (!bContained || ItemDestinations.Contains(DestinationKey)
				|| (Claim && *Claim != Operation.SourcePackage))
			{
				return Fail(Report, FText::Format(LOCTEXT("UnsafeDestination", "Escaping or ambiguous destination: {0}"), FText::FromString(Operation.DestinationFile)));
			}
			ItemDestinations.Add(DestinationKey);
			if (!Claim)
			{
				DestinationClaims.Add(DestinationKey, Operation.SourcePackage);
			}
			if (Path.EndsWith(TEXT("VersionInfo.txt")))
			{
				const TSharedPtr<FJsonObject> VersionJson = ImportPolicy::ReadJson(Archive, Root / Path);
				FString MetaHumanVersion;
				// FMetaHumanVersion::ReadFromArchive looks the key up exactly, so other spellings must not pass here.
				const bool bExactKey = VersionJson && Algo::AnyOf(VersionJson->Values,
					[](const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Pair)
					{
						return FString(Pair.Key.ToView()).Equals(TEXT("MetaHumanVersion"), ESearchCase::CaseSensitive);
					});
				if (!bExactKey || !StringField(*VersionJson, TEXT("MetaHumanVersion"), MetaHumanVersion)
					|| !ImportPolicy::IsValidMetaHumanVersion(MetaHumanVersion))
				{
					return Fail(Report, FText::Format(LOCTEXT("InvalidVersionMetadata", "Invalid version metadata: {0}"), FText::FromString(Root / Path)));
				}
			}
			else if (!Path.EndsWith(TEXT(".uasset")))
			{
				// Packages are read during inspection; any other permitted file is read here so a corrupt entry fails
				// before the import starts copying.
				TArray<uint8> Bytes;
				if (!Archive.TryReadFile(Root / Path, Bytes))
				{
					return Fail(Report, FText::Format(LOCTEXT("UnreadableListedFile", "Unreadable archive entry: {0}"), FText::FromString(Root / Path)));
				}
			}
			if (Path.EndsWith(TEXT(".uasset")))
			{
				if (!IsValidSourcePackagePath(Operation.SourcePackage) || !IsValidContentPackagePath(Operation.DestinationPackage)
					|| ItemSources.Contains(FName(Operation.SourcePackage)))
				{
					return Fail(Report, FText::Format(LOCTEXT("InvalidPackageRedirect", "Invalid or ambiguous package redirect for {0}"), FText::FromString(Path)));
				}
				ItemSources.Add(FName(Operation.SourcePackage));
				Packages.Add(MoveTemp(Operation));
			}
			Accounted.Add(Root / Path);
			ListedFiles.Add(Path);
		}
		for (const TPair<FString, FString>& Redirect : Item.Manifest.PackageRedirects)
		{
			if (!ListedFiles.Contains(Redirect.Key + TEXT(".uasset")))
			{
				return Fail(Report, FText::Format(LOCTEXT("UnbundledPackageRedirect", "Redirect does not name a bundled package: {0}"), FText::FromString(Redirect.Key)));
			}
			// Redirects describe external dependencies. The importer loads the root asset from its own file, so a redirect
			// claiming the root package would let another file stand in for it during inspection.
			if (FName(Redirect.Value) == Item.Manifest.DependentPackages[0])
			{
				return Fail(Report, FText::Format(LOCTEXT("RootPackageRedirect", "Redirect names the root package: {0}"), FText::FromString(Redirect.Key)));
			}
		}
		if (ItemSources.Num() != Item.Manifest.DependentPackages.Num())
		{
			return Fail(Report, FText::Format(LOCTEXT("ManifestDependenciesMismatch", "Manifest dependencies and bundled packages disagree: {0}"), FText::FromString(Name)));
		}
		for (const FName Dependency : Item.Manifest.DependentPackages)
		{
			if (!ItemSources.Contains(Dependency))
			{
				return Fail(Report, FText::Format(LOCTEXT("UnbundledManifestDependency", "Manifest dependency is not bundled: {0}"), FText::FromString(Dependency.ToString())));
			}
		}
		ItemSourcePackages.Add(MoveTemp(ItemSources));
		Items.Add(MoveTemp(Item));
	}
	if (Accounted.Num() != Files.Num())
	{
		return Fail(Report, LOCTEXT("UnlistedArchiveFiles", "Archive contains unlisted files; no files were imported."));
	}

	// Destination and dependency checks ask the asset registry about project assets, so it must have finished gathering
	// them; an editor utility it hasn't found yet would otherwise go unreported.
	if (IAssetRegistry::GetChecked().IsLoadingAssets())
	{
		IAssetRegistry::GetChecked().WaitForCompletion();
	}
	TMap<FString, FString> GeneratedParents;
	// Generated class -> the archive file that first bundled it, so class findings are reported against the package.
	TMap<FString, FString> GeneratedClassPackages;
	TSet<FName> ExternalDependencies;
	TMap<FString, FSHAHash> DestinationHashes;
	// Identical copies are inspected once, so a reference only stays inside the archive if every item bundling the copy
	// also bundles what it references.
	TMap<FString, TArray<int32>> DestinationItems;
	for (const FPlannedPackage& Package : Packages)
	{
		DestinationItems.FindOrAdd(Package.DestinationFile.ToLower()).AddUnique(Package.ItemIndex);
	}
	for (const FPlannedPackage& Package : Packages)
	{
		TArray<uint8> Bytes;
		if (!Archive.TryReadFile(Package.ArchivePath, Bytes))
		{
			return Fail(Report, FText::Format(LOCTEXT("UnreadableArchiveEntry", "Unreadable archive entry: {0}"), FText::FromString(Package.ArchivePath)));
		}
		FSHAHash Hash;
		FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num(), Hash.Hash);
		const FString DestinationKey = Package.DestinationFile.ToLower();
		if (const FSHAHash* ClaimedHash = DestinationHashes.Find(DestinationKey))
		{
			if (*ClaimedHash != Hash)
			{
				return Fail(Report, FText::Format(LOCTEXT("DivergentDestination", "Items bundle different files for one ambiguous destination: {0}"), FText::FromString(Package.DestinationFile)));
			}
			// An identical copy of a package that was already inspected adds nothing to check.
			continue;
		}
		DestinationHashes.Add(DestinationKey, Hash);
		if (!CheckDestination(Package.DestinationPackage, Report))
		{
			return false;
		}
		FBundledPackageInfo Inspection;
		FString Diagnostic;
		if (!InspectBundledPackage(Bytes, Package.SourcePackage, Inspection, Diagnostic))
		{
			// What cannot be inspected cannot be vouched for; the user decides whether to import it anyway.
			AddWarning(FText::Format(
				LOCTEXT("PackageNotInspected", "{0}: could not be inspected before import ({1}); its content is unknown."),
				FText::FromString(Package.ArchivePath),
				FText::FromString(Diagnostic)));
			continue;
		}
		if (Inspection.PackageFlags & PKG_ContainsMap)
		{
			return Fail(Report, FText::Format(LOCTEXT("UnsupportedMapPackage", "{0}: map packages are not supported."), FText::FromString(Package.ArchivePath)));
		}
		const FValidatedImportItem* RootItem = Items.FindByPredicate([&Package](const FValidatedImportItem& Item)
		{
			return Item.Manifest.DependentPackages[0] == FName(Package.SourcePackage);
		});
		bool bFoundRootAsset = false;
		bool bExecutable = false;
		bool bHasGeneratedClass = false;
		TMap<FString, const FBundledObject*> ExportsByPath;
		ExportsByPath.Reserve(Inspection.Exports.Num());
		for (const FBundledObject& Object : Inspection.Exports)
		{
			ExportsByPath.FindOrAdd(Object.ObjectPath, &Object);
		}
		for (const FBundledAsset& Asset : Inspection.Assets)
		{
			const FBundledObject* const* FoundExport = ExportsByPath.Find(Asset.ObjectPath);
			const FBundledObject* Export = FoundExport ? *FoundExport : nullptr;
			if (!Export || Export->ClassPath != Asset.ClassPath)
			{
				return Fail(Report, FText::Format(LOCTEXT("RegistryClassMismatch", "Serialized registry and export identities disagree: {0}"), FText::FromString(Package.ArchivePath)));
			}
			if (Asset.ClassPath.StartsWith(TEXT("/Script/")) && !FindObject<UClass>(nullptr, *Asset.ClassPath))
			{
				return Fail(Report, FText::Format(LOCTEXT("UnknownNativeAsset", "The asset class is unavailable for passive classification: {0}"), FText::FromString(Asset.ClassPath)));
			}
			if (RootItem && Asset.ObjectPath == Package.SourcePackage + TEXT(".") + FPackageName::GetShortName(Package.SourcePackage))
			{
				if (Asset.ClassPath != UMetaHumanAssetManager::GetMainAssetClassPathForAssetType(RootItem->Manifest.AssetType).ToString())
				{
					return Fail(Report, FText::Format(LOCTEXT("RootClassMismatch", "The root asset class does not match the manifest asset type: {0}"), FText::FromString(Package.ArchivePath)));
				}
				bFoundRootAsset = true;
			}
			const FString* Startup = Asset.Tags.Find(FName(TEXT("bRunEditorUtilityOnStartup")));
			if (ImportPolicy::IsBlockedStartupValue(Startup))
			{
				AddWarning(FText::Format(LOCTEXT("StartupExecutionTag", "{0}: runs editor code at startup, or its startup setting cannot be classified."), FText::FromString(Package.ArchivePath)));
			}
			if (ImportPolicy::IsEditorExecutable(Asset.ClassPath))
			{
				AddWarning(FText::Format(LOCTEXT("EditorUtilityAsset", "{0}: is an editor utility and can run editor code."), FText::FromString(Package.ArchivePath)));
			}
			bExecutable |= IsExecutableClass(Asset.ClassPath);
			for (const TPair<FName, FString>& Tag : Asset.Tags)
			{
				if (Tag.Key == TEXT("ParentClass") || Tag.Key == TEXT("NativeParentClass"))
				{
					if (ImportPolicy::IsEditorExecutable(Tag.Value))
					{
						AddWarning(FText::Format(LOCTEXT("EditorUtilityParent", "{0}: derives from an editor utility class and can run editor code."), FText::FromString(Package.ArchivePath)));
					}
				}
			}
		}
		if (RootItem && !bFoundRootAsset)
		{
			return Fail(Report, FText::Format(LOCTEXT("MissingRootAsset", "The root package does not contain the expected root asset: {0}"), FText::FromString(Package.ArchivePath)));
		}
		const TArray<int32>& BundlingItems = DestinationItems.FindChecked(DestinationKey);
		auto IsBundled = [&BundlingItems, &ItemSourcePackages](FName Dependency)
		{
			return Algo::AllOf(BundlingItems, [&ItemSourcePackages, Dependency](int32 ItemIndex)
			{
				return ItemSourcePackages[ItemIndex].Contains(Dependency);
			});
		};
		// One utility class shows up as its package, class, default object and functions, so the package gets one warning.
		TArray<FString> UtilityReferences;
		auto InspectObjects = [&UtilityReferences, &IsBundled, &ExternalDependencies](const TArray<FBundledObject>& Objects)
		{
			for (const FBundledObject& Object : Objects)
			{
				if (ImportPolicy::IsEditorExecutable(Object.ClassPath) || ImportPolicy::IsEditorExecutable(Object.ObjectPath)
					|| ImportPolicy::IsEditorExecutable(Object.SuperPath))
				{
					UtilityReferences.Add(Object.ObjectPath);
				}
				// Project content is not always under /Game: content plugins and UEFN projects have their own roots.
				if (!Object.ObjectPath.StartsWith(TEXT("/Script/")))
				{
					const FName Dependency(FPackageName::ObjectPathToPackageName(Object.ObjectPath));
					if (!IsBundled(Dependency))
					{
						ExternalDependencies.Add(Dependency);
					}
				}
			}
		};
		InspectObjects(Inspection.Imports);
		InspectObjects(Inspection.Exports);
		if (!UtilityReferences.IsEmpty())
		{
			AddWarning(FText::Format(
				LOCTEXT("EditorUtilityDependency", "{0}: uses editor utility code ({1} references, including {2})."),
				FText::FromString(Package.ArchivePath),
				FText::AsNumber(UtilityReferences.Num()),
				FText::FromString(UtilityReferences[0])));
		}
		for (const FBundledObject& Export : Inspection.Exports)
		{
			bExecutable |= IsExecutableClass(Export.ClassPath);
			if (Export.ClassPath.Contains(TEXT("GeneratedClass")))
			{
				bHasGeneratedClass = true;
				// Items may each bundle the same external dependency; only a conflicting parent is ambiguous.
				const FString* KnownParent = GeneratedParents.Find(Export.ObjectPath);
				if (Export.SuperPath.IsEmpty() || (KnownParent && *KnownParent != Export.SuperPath))
				{
					return Fail(Report, FText::Format(LOCTEXT("InvalidGeneratedClassAncestry", "{0}: generated class ancestry is missing or ambiguous."), FText::FromString(Package.ArchivePath)));
				}
				GeneratedParents.Add(Export.ObjectPath, Export.SuperPath);
				GeneratedClassPackages.FindOrAdd(Export.ObjectPath, Package.ArchivePath);
			}
		}
		if (bExecutable && !bHasGeneratedClass)
		{
			AddWarning(FText::Format(LOCTEXT("UnclassifiedExecutablePackage", "{0}: contains executable content whose class ancestry cannot be inspected."), FText::FromString(Package.ArchivePath)));
		}
		Warnings.Append(ImportPolicy::FindCapabilityWarnings(Package.ArchivePath, Inspection.Names));
		for (const FSoftObjectPath& Path : Inspection.SoftObjectPaths)
		{
			const FName Dependency = Path.GetLongPackageFName();
			if (!Dependency.IsNone() && !IsBundled(Dependency))
			{
				ExternalDependencies.Add(Dependency);
			}
		}
		for (FName Dependency : Inspection.SoftPackageReferences)
		{
			if (!IsBundled(Dependency))
			{
				ExternalDependencies.Add(Dependency);
			}
			if (ImportPolicy::IsEditorExecutable(Dependency.ToString()))
			{
				AddWarning(FText::Format(LOCTEXT("EditorExecutableSoftDependency", "{0}: references editor utility code: {1}"), FText::FromString(Package.ArchivePath), FText::FromString(Dependency.ToString())));
			}
		}
	}
	for (const TPair<FString, FString>& Class : GeneratedParents)
	{
		FString Parent = Class.Value;
		TSet<FString> Visited;
		while (!Parent.StartsWith(TEXT("/Script/")))
		{
			if (Visited.Contains(Parent) || Visited.Num() >= 128)
			{
				return Fail(Report, FText::Format(LOCTEXT("GeneratedClassAncestryLimitExceeded", "{0}: cyclic or excessive generated class ancestry."), FText::FromString(Class.Key)));
			}
			Visited.Add(Parent);
			const FString* Next = GeneratedParents.Find(Parent);
			if (!Next)
			{
				break;
			}
			Parent = *Next;
		}
		const UClass* NativeClass = Parent.StartsWith(TEXT("/Script/")) ? FindObject<UClass>(nullptr, *Parent) : nullptr;
		if (!NativeClass)
		{
			AddWarning(FText::Format(
				LOCTEXT("UnclassifiedSuperclass", "{0}: derives from a class that cannot be inspected before import: {1}"),
				FText::FromString(GeneratedClassPackages.FindChecked(Class.Key)),
				FText::FromString(Parent)));
			continue;
		}
		for (const UClass* Ancestor = NativeClass; Ancestor; Ancestor = Ancestor->GetSuperClass())
		{
			if (ImportPolicy::IsEditorExecutable(Ancestor->GetPathName()))
			{
				// Worded like the registry-tag finding for the same package, so the two collapse into one warning.
				AddWarning(FText::Format(
					LOCTEXT("EditorUtilityAncestor", "{0}: derives from an editor utility class and can run editor code."),
					FText::FromString(GeneratedClassPackages.FindChecked(Class.Key))));
				break;
			}
		}
	}
	TArray<FName> PendingDependencies = ExternalDependencies.Array();
	for (int32 Index = 0; Index < PendingDependencies.Num(); ++Index)
	{
		if (PendingDependencies.Num() > MaxFiles)
		{
			// A benign archive can reach much of a large project; the user decides on what was not inspected.
			AddWarning(LOCTEXT("ExternalDependencyLimitExceeded", "Some project assets the package depends on were not inspected, because there are too many."));
			break;
		}
		const FName Dependency = PendingDependencies[Index];
		TArray<FAssetData> Assets;
		// Loaded assets are included, because a reference resolves to the loaded asset rather than the one on disk.
		IAssetRegistry::GetChecked().GetAssetsByPackageName(Dependency, Assets, false);
		for (const FAssetData& Asset : Assets)
		{
			FString Startup;
			FString Parent;
			Asset.GetTagValue(TEXT("NativeParentClass"), Parent);
			if (ImportPolicy::IsEditorExecutable(Asset.AssetClassPath.ToString()) || ImportPolicy::IsEditorExecutable(Parent)
				|| (Asset.GetTagValue(TEXT("bRunEditorUtilityOnStartup"), Startup) && !Startup.Equals(TEXT("False"), ESearchCase::IgnoreCase)))
			{
				AddWarning(FText::Format(LOCTEXT("ExecutableProjectDependency", "References a project asset that runs editor utility or startup code: {0}"), FText::FromString(Dependency.ToString())));
			}
		}
		TArray<FName> Children;
		IAssetRegistry::GetChecked().GetDependencies(Dependency, Children);
		for (FName Child : Children)
		{
			// Project packages are not redirected to bundled copies, so their own references always resolve in the project.
			// Engine content ships with the editor rather than the project, so it is not crawled.
			const FString ChildName = Child.ToString();
			if (!ChildName.StartsWith(TEXT("/Script/")) && !ChildName.StartsWith(TEXT("/Engine/")) && !ExternalDependencies.Contains(Child))
			{
				ExternalDependencies.Add(Child);
				PendingDependencies.Add(Child);
			}
		}
	}
	return true;
}

bool FValidatedImportPlan::CheckDestination(const FString& PackageName, UMetaHumanAssetReport* Report)
{
	if (FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Package, FCoreRedirectObjectName(PackageName)).PackageName != FName(PackageName))
	{
		return Fail(Report, FText::Format(LOCTEXT("RedirectedDestination", "Destination already has a project package redirect: {0}"), FText::FromString(PackageName)));
	}
	TArray<FAssetData> Existing;
	IAssetRegistry::GetChecked().GetAssetsByPackageName(FName(PackageName), Existing, false);
	for (const FAssetData& Asset : Existing)
	{
		FString Startup;
		const bool bStartupTagPresent = Asset.GetTagValue(FName(TEXT("bRunEditorUtilityOnStartup")), Startup);
		if (ImportPolicy::IsEditorExecutable(Asset.AssetClassPath.ToString()) || (bStartupTagPresent && !Startup.Equals(TEXT("False"), ESearchCase::IgnoreCase)))
		{
			AddWarning(FText::Format(LOCTEXT("ExecutableAssetDestination", "Replaces a project editor utility or startup-run asset: {0}"), FText::FromString(PackageName)));
		}
	}
	if (GConfig)
	{
		for (const FString& Ini : {GEditorPerProjectIni, GEditorIni})
		{
			for (const TCHAR* Key : {TEXT("StartupObjects"), TEXT("LoadedUIs")})
			{
				TArray<FString> Paths;
				GConfig->GetArray(TEXT("/Script/Blutility.EditorUtilitySubsystem"), Key, Paths, Ini);
				for (const FString& Path : Paths)
				{
					if (Path.Contains(PackageName + TEXT("."), ESearchCase::IgnoreCase) || Path.Equals(PackageName, ESearchCase::IgnoreCase))
					{
						AddWarning(FText::Format(LOCTEXT("StartupObjectDestination", "Replaces a project asset configured as an editor startup object or restored widget: {0}"), FText::FromString(PackageName)));
					}
				}
			}
		}
	}
	return true;
}

void FValidatedImportPlan::AddWarning(const FText& Warning)
{
	if (!Warnings.ContainsByPredicate([&Warning](const FText& Existing) { return Existing.EqualTo(Warning); }))
	{
		Warnings.Add(Warning);
	}
}
}

#undef LOCTEXT_NAMESPACE
