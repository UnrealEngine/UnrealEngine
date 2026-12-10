// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ASDPSDBManifest.h"
#include "ASDJsonUtils.h"
#include "Misc/Paths.h"

#include "Serialization/JsonReader.h"
#include "Serialization/MemoryReader.h"

namespace ASDCore
{

static const TCHAR* const BptManifestSuffix = TEXT(".manifest");
static const TCHAR* const BptPathSuffix = TEXT(".psdb.manifest");
static const TCHAR* const OnDemandTocSuffix = TEXT(".uondemandtoc");
static const TCHAR* const OnDemandPathSuffix = TEXT(".psdb.uondemandtoc");

/** JSON value for a kind. Not named LexToString: an overload in this namespace would hide the global ones. */
static const TCHAR* GetArtifactKindName(EASDPSDBArtifactKind Kind)
{
	switch (Kind)
	{
	case EASDPSDBArtifactKind::Bpt:
		return TEXT("bpt");
	case EASDPSDBArtifactKind::OnDemand:
		return TEXT("ondemand");
	default:
		return TEXT("psdb");
	}
}

static bool TryParseArtifactKind(const FString& Value, EASDPSDBArtifactKind& OutKind)
{
	if (Value.Equals(TEXT("psdb"), ESearchCase::CaseSensitive))
	{
		OutKind = EASDPSDBArtifactKind::Psdb;
		return true;
	}
	if (Value.Equals(TEXT("bpt"), ESearchCase::CaseSensitive))
	{
		OutKind = EASDPSDBArtifactKind::Bpt;
		return true;
	}
	if (Value.Equals(TEXT("ondemand"), ESearchCase::CaseSensitive))
	{
		OutKind = EASDPSDBArtifactKind::OnDemand;
		return true;
	}
	return false;
}

/** A bpt entry's path must name '<name>.psdb.manifest', an ondemand entry's '<name>.psdb.uondemandtoc'. Shared by
 *  the writer and the parser so the rule cannot drift between them. */
static bool HasValidKindPath(const FASDPSDBManifestEntry& Entry, FString& OutError)
{
	if (Entry.Kind == EASDPSDBArtifactKind::Bpt && !Entry.Path.EndsWith(BptPathSuffix, ESearchCase::IgnoreCase))
	{
		OutError = FString::Printf(TEXT("Manifest entry '%s' of kind bpt must end in '%s'"), *Entry.Path, BptPathSuffix);
		return false;
	}
	if (Entry.Kind == EASDPSDBArtifactKind::OnDemand && !Entry.Path.EndsWith(OnDemandPathSuffix, ESearchCase::IgnoreCase))
	{
		OutError = FString::Printf(TEXT("Manifest entry '%s' of kind ondemand must end in '%s'"), *Entry.Path, OnDemandPathSuffix);
		return false;
	}
	return true;
}

/** Sizes feed disk-space checks, so a negative one is rejected. Shared by the writer and the parser. */
static bool HasValidSizes(const FASDPSDBManifestEntry& Entry, FString& OutError)
{
	if (Entry.ArtifactSize < 0 || Entry.PSDBSize < 0)
	{
		OutError = FString::Printf(TEXT("Manifest entry '%s' has a negative artifactSize or psdbSize"), *Entry.Path);
		return false;
	}
	return true;
}

FString GetASDPSDBLogicalFilename(const FASDPSDBManifestEntry& Entry)
{
	FString Filename = FPaths::GetCleanFilename(Entry.Path);
	if (Entry.Kind == EASDPSDBArtifactKind::Bpt)
	{
		Filename.RemoveFromEnd(BptManifestSuffix, ESearchCase::IgnoreCase);
	}
	else if (Entry.Kind == EASDPSDBArtifactKind::OnDemand)
	{
		Filename.RemoveFromEnd(OnDemandTocSuffix, ESearchCase::IgnoreCase);
	}
	return Filename;
}

bool IsSafePSDBManifestPath(const FString& Path)
{
	// ':' covers URL schemes, drive letters, drive-relative paths and NTFS alternate data streams.
	if (Path.IsEmpty() || Path.StartsWith(TEXT("/")) || Path.Contains(TEXT("\\")) || Path.Contains(TEXT(":")))
	{
		return false;
	}

	TArray<FString> Components;
	Path.ParseIntoArray(Components, TEXT("/"), false);
	for (const FString& Component : Components)
	{
		if (Component.IsEmpty() || Component == TEXT("..") || Component == TEXT("."))
		{
			return false;
		}
	}
	return !Components.IsEmpty();
}

bool WriteASDPSDBManifest(const FString& FilePath, const FASDPSDBManifest& Manifest, FString& OutError)
{
	FString Json;
	TSharedRef<FASDJsonWriter> Writer = FASDJsonWriterFactory::Create(&Json);

	Writer->WriteObjectStart();
	Writer->WriteValue(TEXT("schemaVersion"), ASDPSDBManifestVersion);
	Writer->WriteValue(TEXT("sourceBuild"), Manifest.SourceBuild);
	WriteHashField(Writer, TEXT("sodbId"), Manifest.SODBId);

	Writer->WriteObjectStart(TEXT("identity"));
	Writer->WriteValue(TEXT("appName"), Manifest.Identity.AppName);
	Writer->WriteValue(TEXT("exeFilename"), Manifest.Identity.ExeFilename);
	Writer->WriteValue(TEXT("engineName"), Manifest.Identity.EngineName);
	Writer->WriteValue(TEXT("appVersion"), LexToString(Manifest.Identity.AppVersion));
	Writer->WriteValue(TEXT("engineVersion"), LexToString(Manifest.Identity.EngineVersion));
	Writer->WriteObjectEnd();

	Writer->WriteArrayStart(TEXT("files"));
	for (const FASDPSDBManifestEntry& Entry : Manifest.Files)
	{
		if (!IsSafePSDBManifestPath(Entry.Path))
		{
			OutError = FString::Printf(TEXT("Manifest entry has an unsafe path: '%s'"), *Entry.Path);
			return false;
		}
		if (!HasValidKindPath(Entry, OutError) || !HasValidSizes(Entry, OutError))
		{
			return false;
		}

		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("adapterFamily"), Entry.AdapterFamily);
		Writer->WriteValue(TEXT("abi"), LexToString(Entry.ABI));
		Writer->WriteValue(TEXT("path"), Entry.Path);
		Writer->WriteValue(TEXT("kind"), GetArtifactKindName(Entry.Kind));
		Writer->WriteValue(TEXT("artifactSize"), Entry.ArtifactSize);
		WriteHashField(Writer, TEXT("artifactId"), Entry.ArtifactId);
		Writer->WriteValue(TEXT("psdbSize"), Entry.PSDBSize);
		WriteHashField(Writer, TEXT("psdbId"), Entry.PSDBId);
		if (!Entry.CompileInputsId.IsZero())
		{
			WriteHashField(Writer, TEXT("compileInputsId"), Entry.CompileInputsId);
		}
		if (!Entry.CompilerVersion.IsEmpty())
		{
			Writer->WriteValue(TEXT("compilerVersion"), Entry.CompilerVersion);
		}
		Writer->WriteObjectEnd();
	}
	Writer->WriteArrayEnd();

	Writer->WriteObjectEnd();
	Writer->Close();

	return SaveJsonToFile(FilePath, Json, OutError);
}

/** Parse everything below schemaVersion. */
static bool ParseManifestBody(const TSharedPtr<FJsonObject>& RootObject, FASDPSDBManifest& OutManifest, FString& OutError)
{
	if (!RootObject->TryGetStringField(TEXT("sourceBuild"), OutManifest.SourceBuild))
	{
		OutError = TEXT("Manifest is missing sourceBuild");
		return false;
	}

	OutManifest.SODBId = ReadHashField(RootObject, TEXT("sodbId"));

	const TSharedPtr<FJsonObject>* IdentityObject = nullptr;
	if (RootObject->TryGetObjectField(TEXT("identity"), IdentityObject) && IdentityObject != nullptr && IdentityObject->IsValid())
	{
		(*IdentityObject)->TryGetStringField(TEXT("appName"), OutManifest.Identity.AppName);
		(*IdentityObject)->TryGetStringField(TEXT("exeFilename"), OutManifest.Identity.ExeFilename);
		(*IdentityObject)->TryGetStringField(TEXT("engineName"), OutManifest.Identity.EngineName);
		ReadDecimalStringField(*IdentityObject, TEXT("appVersion"), OutManifest.Identity.AppVersion);
		ReadDecimalStringField(*IdentityObject, TEXT("engineVersion"), OutManifest.Identity.EngineVersion);
	}

	const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
	if (!RootObject->TryGetArrayField(TEXT("files"), Files))
	{
		OutError = TEXT("Manifest has no files array");
		return false;
	}

	for (const TSharedPtr<FJsonValue>& FileValue : *Files)
	{
		const TSharedPtr<FJsonObject>* FileObject = nullptr;
		if (!FileValue.IsValid() || !FileValue->TryGetObject(FileObject) || FileObject == nullptr || !FileObject->IsValid())
		{
			OutError = TEXT("Manifest contains an invalid file entry");
			return false;
		}

		FASDPSDBManifestEntry& Entry = OutManifest.Files.AddDefaulted_GetRef();
		if (!(*FileObject)->TryGetStringField(TEXT("adapterFamily"), Entry.AdapterFamily) ||
			!(*FileObject)->TryGetStringField(TEXT("path"), Entry.Path))
		{
			OutError = TEXT("Manifest file entry is missing adapterFamily or path");
			return false;
		}
		if (!IsSafePSDBManifestPath(Entry.Path))
		{
			OutError = FString::Printf(TEXT("Manifest entry has an unsafe path: '%s'"), *Entry.Path);
			return false;
		}

		FString KindString;
		if (!(*FileObject)->TryGetStringField(TEXT("kind"), KindString) || !TryParseArtifactKind(KindString, Entry.Kind))
		{
			OutError = FString::Printf(TEXT("Manifest entry '%s' has a missing or unknown kind"), *Entry.Path);
			return false;
		}
		if (!HasValidKindPath(Entry, OutError))
		{
			return false;
		}

		if (!ReadDecimalStringField(*FileObject, TEXT("abi"), Entry.ABI))
		{
			OutError = FString::Printf(TEXT("Manifest entry '%s' has a missing or invalid abi"), *Entry.Path);
			return false;
		}

		if (!(*FileObject)->TryGetNumberField(TEXT("artifactSize"), Entry.ArtifactSize) ||
			!(*FileObject)->TryGetNumberField(TEXT("psdbSize"), Entry.PSDBSize))
		{
			OutError = FString::Printf(TEXT("Manifest entry '%s' is missing artifactSize or psdbSize"), *Entry.Path);
			return false;
		}
		if (!HasValidSizes(Entry, OutError))
		{
			return false;
		}

		Entry.ArtifactId = ReadHashField(*FileObject, TEXT("artifactId"));
		Entry.PSDBId     = ReadHashField(*FileObject, TEXT("psdbId"));
		if (Entry.ArtifactId.IsZero() || Entry.PSDBId.IsZero())
		{
			OutError = FString::Printf(TEXT("Manifest entry '%s' is missing a valid artifactId or psdbId"), *Entry.Path);
			return false;
		}

		Entry.CompileInputsId = ReadHashField(*FileObject, TEXT("compileInputsId"));
		(*FileObject)->TryGetStringField(TEXT("compilerVersion"), Entry.CompilerVersion);
	}

	if (OutManifest.SODBId.IsZero() && !OutManifest.Files.IsEmpty())
	{
		OutError = TEXT("Manifest is missing a valid sodbId");
		return false;
	}

	return true;
}

bool ParseASDPSDBManifest(TConstArrayView<uint8> Utf8Json, FASDPSDBManifest& OutManifest, FString& OutError)
{
	OutManifest = FASDPSDBManifest();
	OutError.Reset();

	FMemoryReaderView Reader(MakeMemoryView(Utf8Json));
	TSharedRef<TJsonReader<UTF8CHAR>> JsonReader = TJsonReaderFactory<UTF8CHAR>::Create(&Reader);

	TSharedPtr<FJsonObject> RootObject;
	if (!FJsonSerializer::Deserialize(JsonReader, RootObject) || !RootObject.IsValid())
	{
		OutError = TEXT("Could not parse manifest JSON");
		return false;
	}

	// A typed check keeps "3" (string) or 3.5 from passing as a version.
	double SchemaVersionValue = 0.0;
	if (!RootObject->HasTypedField<EJson::Number>(TEXT("schemaVersion"))
		|| !RootObject->TryGetNumberField(TEXT("schemaVersion"), SchemaVersionValue))
	{
		OutError = TEXT("Manifest has a missing or invalid schemaVersion");
		return false;
	}
	// Older and newer manifests are not read: builds are published by a single tool version.
	if (SchemaVersionValue != double(ASDPSDBManifestVersion))
	{
		OutError = FString::Printf(TEXT("Unsupported manifest schemaVersion %g (expected %d)"),
			SchemaVersionValue, ASDPSDBManifestVersion);
		return false;
	}

	if (!ParseManifestBody(RootObject, OutManifest, OutError))
	{
		OutManifest = FASDPSDBManifest();
		return false;
	}
	return true;
}

bool ApplyASDPSDBManifestDelta(
	const FASDPSDBManifest* Baseline,
	const FASDPSDBManifest& Delta,
	const TSet<FASDPSDBGroupKey>& ReplacedGroups,
	FASDPSDBManifest& OutFinal,
	FString& OutError)
{
	OutFinal = FASDPSDBManifest();
	OutError.Reset();

	FASDPSDBManifest Final;
	if (Baseline)
	{
		if (Baseline->SODBId.IsZero() || Baseline->SODBId != Delta.SODBId)
		{
			OutError = TEXT("Baseline and delta manifests must have the same valid SODB ID");
			return false;
		}
		for (const FASDPSDBManifestEntry& Entry : Delta.Files)
		{
			if (!ReplacedGroups.Contains(FASDPSDBGroupKey(Entry.AdapterFamily, Entry.ABI)))
			{
				OutError = FString::Printf(TEXT("Delta entry '%s' belongs to group '%s' / %llu, which is not being replaced"),
					*Entry.Path, *Entry.AdapterFamily, Entry.ABI);
				return false;
			}
		}

		// Preserve the source application's identity and provenance, not the current tool's defaults.
		Final = *Baseline;
		Final.Files.RemoveAll([&ReplacedGroups](const FASDPSDBManifestEntry& Entry)
		{
			return ReplacedGroups.Contains(FASDPSDBGroupKey(Entry.AdapterFamily, Entry.ABI));
		});
		Final.Files.Append(Delta.Files);
	}
	else
	{
		Final = Delta;
	}

	// Key by installed filename, so entries of different kinds for the same file collide; FString keys
	// also reject case-only collisions.
	TSet<TTuple<FString, uint64, FString>> CoveredArtifacts;
	TSet<FString> Paths;
	for (const FASDPSDBManifestEntry& Entry : Final.Files)
	{
		if (!IsSafePSDBManifestPath(Entry.Path))
		{
			OutError = FString::Printf(TEXT("Manifest has an unsafe PSDB path '%s'"), *Entry.Path);
			return false;
		}

		bool bAlreadyCovered = false;
		const FString LogicalFilename = GetASDPSDBLogicalFilename(Entry);
		CoveredArtifacts.Add(MakeTuple(Entry.AdapterFamily, Entry.ABI, LogicalFilename), &bAlreadyCovered);
		if (bAlreadyCovered)
		{
			OutError = FString::Printf(TEXT("Duplicate adapter-family/ABI/filename in final manifest: '%s' / %llu / '%s'"),
				*Entry.AdapterFamily, Entry.ABI, *LogicalFilename);
			return false;
		}

		bool bPathAlreadyUsed = false;
		Paths.Add(Entry.Path, &bPathAlreadyUsed);
		if (bPathAlreadyUsed)
		{
			OutError = FString::Printf(TEXT("Duplicate PSDB path in final manifest: '%s'"), *Entry.Path);
			return false;
		}
	}

	Final.Files.Sort([](const FASDPSDBManifestEntry& Left, const FASDPSDBManifestEntry& Right)
	{
		const int32 FamilyOrder = Left.AdapterFamily.Compare(Right.AdapterFamily);
		if (FamilyOrder != 0)
		{
			return FamilyOrder < 0;
		}
		if (Left.ABI != Right.ABI)
		{
			return Left.ABI < Right.ABI;
		}
		return Left.Path.Compare(Right.Path) < 0;
	});
	OutFinal = MoveTemp(Final);
	return true;
}

} // namespace ASDCore
