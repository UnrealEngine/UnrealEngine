// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cooker/SelectorFileArtifact.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Cooker/GFPSelectorClassHarvest.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Logging/LogMacros.h"
#include "Misc/Char.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/CompactBinaryWriter.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/CookedScriptPathAliases.h"
#include "UObject/CoreRedirects.h"
#include "UObject/NameTypes.h"
#include "UObject/TopLevelAssetPath.h"

namespace UE::Cook
{

DEFINE_LOG_CATEGORY_STATIC(LogSelectorFileArtifact, Log, All);

FGatherSelectorClassHarvestDocuments FGFPSelectorClassHarvest::GatherDocuments;

// Strips // line comments, /* */ block comments, and trailing commas from a JSON string so the strict
// FJsonSerializer accepts the same lenient input the C# selector-file reader already tolerates. String
// literals (and their escape sequences) are preserved verbatim.
static void StripJsonCommentsAndTrailingCommas(FString& InOut)
{
	FString WithoutComments;
	WithoutComments.Reserve(InOut.Len());

	const int32 Len = InOut.Len();
	bool bInString = false;
	for (int32 Index = 0; Index < Len; ++Index)
	{
		const TCHAR Char = InOut[Index];
		if (bInString)
		{
			WithoutComments.AppendChar(Char);
			if (Char == TEXT('\\') && Index + 1 < Len)
			{
				WithoutComments.AppendChar(InOut[++Index]);
			}
			else if (Char == TEXT('"'))
			{
				bInString = false;
			}
			continue;
		}

		if (Char == TEXT('"'))
		{
			bInString = true;
			WithoutComments.AppendChar(Char);
			continue;
		}

		if (Char == TEXT('/') && Index + 1 < Len)
		{
			const TCHAR Next = InOut[Index + 1];
			if (Next == TEXT('/'))
			{
				Index += 2;
				while (Index < Len && InOut[Index] != TEXT('\n') && InOut[Index] != TEXT('\r'))
				{
					++Index;
				}
				// Step back so the loop's increment re-processes the line break as ordinary whitespace.
				--Index;
				continue;
			}
			if (Next == TEXT('*'))
			{
				Index += 2;
				while (Index + 1 < Len && !(InOut[Index] == TEXT('*') && InOut[Index + 1] == TEXT('/')))
				{
					++Index;
				}
				// Advance past the '*'; the loop's increment consumes the closing '/'.
				++Index;
				continue;
			}
		}

		WithoutComments.AppendChar(Char);
	}

	FString Cleaned;
	Cleaned.Reserve(WithoutComments.Len());

	const int32 CommentFreeLen = WithoutComments.Len();
	bInString = false;
	for (int32 Index = 0; Index < CommentFreeLen; ++Index)
	{
		const TCHAR Char = WithoutComments[Index];
		if (bInString)
		{
			Cleaned.AppendChar(Char);
			if (Char == TEXT('\\') && Index + 1 < CommentFreeLen)
			{
				Cleaned.AppendChar(WithoutComments[++Index]);
			}
			else if (Char == TEXT('"'))
			{
				bInString = false;
			}
			continue;
		}

		if (Char == TEXT('"'))
		{
			bInString = true;
			Cleaned.AppendChar(Char);
			continue;
		}

		if (Char == TEXT(','))
		{
			int32 Lookahead = Index + 1;
			while (Lookahead < CommentFreeLen && FChar::IsWhitespace(WithoutComments[Lookahead]))
			{
				++Lookahead;
			}
			if (Lookahead < CommentFreeLen && (WithoutComments[Lookahead] == TEXT('}') || WithoutComments[Lookahead] == TEXT(']')))
			{
				continue;
			}
		}

		Cleaned.AppendChar(Char);
	}

	InOut = MoveTemp(Cleaned);
}

namespace SelectorFileArtifact_Private
{
	// FTopLevelAssetPath raises an ensure for a class name that is neither an object path nor an ExportText path wrapping
	// one (e.g. "StaticMesh"). This applies the same test so such names can be skipped with a warning instead.
	static bool IsShortClassName(const FString& ClassPathString)
	{
		if (ClassPathString.IsEmpty() || ClassPathString.Equals(TEXT("None"), ESearchCase::CaseSensitive))
		{
			return false;
		}

		if (ClassPathString[0] == TEXT('/') && ClassPathString[ClassPathString.Len() - 1] != TEXT('\''))
		{
			return false;
		}

		const FString ObjectPath = FPackageName::ExportTextPathToObjectPath(ClassPathString);
		return ObjectPath.IsEmpty() || ObjectPath[0] != TEXT('/');
	}
}

FString FSelectorFileArtifact::GetArtifactName() const
{
	return FString(TEXT("SelectorFile"));
}

void FSelectorFileArtifact::GatherClassesAndSubClasses(const TArray<FTopLevelAssetPath>& InputClasses, TSet<FTopLevelAssetPath>& OutClasses) const
{
	IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();
	// Selector files may name a class by a path it has since been redirected from; the registry only knows the current one.
	TArray<FTopLevelAssetPath> CurrentClasses;
	CurrentClasses.Reserve(InputClasses.Num());
	for (const FTopLevelAssetPath& InputClass : InputClasses)
	{
		const FCoreRedirectObjectName Current = FCoreRedirects::GetRedirectedName(ECoreRedirectFlags::Type_Class, FCoreRedirectObjectName(InputClass));
		CurrentClasses.Emplace(Current.PackageName, Current.ObjectName);
	}
	OutClasses.Append(CurrentClasses);
	TSet<FTopLevelAssetPath> Derived;
	AssetRegistry.GetDerivedClassNames(CurrentClasses, /*ExcludedClassNames*/ TSet<FTopLevelAssetPath>(), Derived);
	OutClasses.Append(Derived);
}

void FSelectorFileArtifact::HarvestClassesFromJson(const FString& Source, const FString& JsonText, TSet<FTopLevelAssetPath>& OutClasses)
{
	using namespace SelectorFileArtifact_Private;

	auto HarvestClassArray = [&Source, &OutClasses](const TArray<TSharedPtr<FJsonValue>>& ClassValues)
	{
		for (const TSharedPtr<FJsonValue>& ClassValue : ClassValues)
		{
			// TryGetString would also stringify numbers and booleans; those are a wrong shape, not a class name.
			FString ClassString;
			if (!ClassValue.IsValid() || ClassValue->Type != EJson::String || !ClassValue->TryGetString(ClassString))
			{
				continue;
			}

			// FName creation fatally asserts on names this long, so it must be rejected before FTopLevelAssetPath.
			if (ClassString.Len() >= NAME_SIZE)
			{
				UE_LOGF(LogSelectorFileArtifact, Warning, "Selector file '%ls' names a class of %d characters, over the %d-character name limit; skipping that class.", *Source, ClassString.Len(), NAME_SIZE - 1);
				continue;
			}

			if (IsShortClassName(ClassString))
			{
				UE_LOGF(LogSelectorFileArtifact, Warning, "Selector file '%ls' names class '%ls', which is not a full object path (e.g. /Script/Engine.StaticMesh); skipping that class.", *Source, *ClassString);
				continue;
			}

			FTopLevelAssetPath ClassPath(ClassString);
			if (!ClassPath.IsNull())
			{
				OutClasses.Add(ClassPath);
			}
		}
	};

	FString JsonString = JsonText;
	StripJsonCommentsAndTrailingCommas(JsonString);

	TSharedPtr<FJsonObject> RootObject;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonString);
	if (!FJsonSerializer::Deserialize(Reader, RootObject) || !RootObject.IsValid())
	{
		UE_LOGF(LogSelectorFileArtifact, Warning, "Selector file '%ls' is not valid JSON; skipping.", *Source);
		return;
	}

	// Schema is sparse: harvest classes from policies[].searchClasses[] and policies[].filters[].classes[],
	// tolerating any missing key or field.
	const TArray<TSharedPtr<FJsonValue>>* Policies = nullptr;
	if (!RootObject->TryGetArrayField(TEXT("policies"), Policies))
	{
		return;
	}

	for (const TSharedPtr<FJsonValue>& PolicyValue : *Policies)
	{
		const TSharedPtr<FJsonObject>* Policy = nullptr;
		if (!PolicyValue.IsValid() || !PolicyValue->TryGetObject(Policy))
		{
			continue;
		}

		const TArray<TSharedPtr<FJsonValue>>* SearchClasses = nullptr;
		if ((*Policy)->TryGetArrayField(TEXT("searchClasses"), SearchClasses))
		{
			HarvestClassArray(*SearchClasses);
		}

		const TArray<TSharedPtr<FJsonValue>>* Filters = nullptr;
		if ((*Policy)->TryGetArrayField(TEXT("filters"), Filters))
		{
			for (const TSharedPtr<FJsonValue>& FilterValue : *Filters)
			{
				const TSharedPtr<FJsonObject>* Filter = nullptr;
				if (!FilterValue.IsValid() || !FilterValue->TryGetObject(Filter))
				{
					continue;
				}

				const TArray<TSharedPtr<FJsonValue>>* FilterClasses = nullptr;
				if ((*Filter)->TryGetArrayField(TEXT("classes"), FilterClasses))
				{
					HarvestClassArray(*FilterClasses);
				}
			}
		}
	}
}

void FSelectorFileArtifact::GatherSelectorClasses(TSet<FTopLevelAssetPath>& OutClasses) const
{
	TArray<FString> SelectorFiles;
	GConfig->GetArray(TEXT("OplogChunkAssignment"), TEXT("SelectorFile"), SelectorFiles, GGameIni);

	// A filter may select textures or static meshes purely through dimension/lod-group predicates with no explicit
	// "classes"; the resolver implies the class in that case. Their descendant hierarchies must therefore always be
	// emitted whenever any selector file is configured, even if no policy names them.
	OutClasses.Add(FTopLevelAssetPath("/Script/Engine", "Texture"));
	OutClasses.Add(FTopLevelAssetPath("/Script/Engine", "StaticMesh"));

	for (const FString& SelectorFile : SelectorFiles)
	{
		FString ResolvedPath = SelectorFile;
		if (FPaths::IsRelative(ResolvedPath))
		{
			ResolvedPath = FPaths::Combine(FPaths::ProjectDir(), ResolvedPath);
		}

		FString JsonString;
		if (!FFileHelper::LoadFileToString(JsonString, *ResolvedPath))
		{
			UE_LOGF(LogSelectorFileArtifact, Warning, "Selector file '%ls' could not be loaded; skipping.", *ResolvedPath);
			continue;
		}

		HarvestClassesFromJson(ResolvedPath, JsonString, OutClasses);
	}

	TArray<FSelectorClassHarvestDocument> HarvestDocuments;
	FGFPSelectorClassHarvest::GatherDocuments.Broadcast(HarvestDocuments);
	for (const FSelectorClassHarvestDocument& Document : HarvestDocuments)
	{
		HarvestClassesFromJson(Document.Key, Document.Value, OutClasses);
	}
}

void FSelectorFileArtifact::StoreDataInOplog(Artifact::FStoreDataInOplogContext& Context)
{
	TSet<FTopLevelAssetPath> SelectorClasses;
	GatherSelectorClasses(SelectorClasses);

	TArray<FTopLevelAssetPath> SortedParents = SelectorClasses.Array();
	SortedParents.Sort([](const FTopLevelAssetPath& A, const FTopLevelAssetPath& B)
	{
		return A.Compare(B) < 0;
	});

	FCbWriter SelectorWriter;
	SelectorWriter.BeginObject();
	SelectorWriter.BeginArray("entries");
	for (const FTopLevelAssetPath& ParentClass : SortedParents)
	{
		TSet<FTopLevelAssetPath> ClassesAndSubClasses;
		ClassesAndSubClasses.Add(ParentClass);
		GatherClassesAndSubClasses({ ParentClass }, ClassesAndSubClasses);

		TArray<FTopLevelAssetPath> SortedDescendants = ClassesAndSubClasses.Array();
		SortedDescendants.Sort([](const FTopLevelAssetPath& A, const FTopLevelAssetPath& B)
		{
			return A.Compare(B) < 0;
		});

		SelectorWriter.BeginObject();
		SelectorWriter.AddString(ANSITEXTVIEW("parent"), UE::CookedScriptPathAliases::GetCookedPath(ParentClass).ToString());
		SelectorWriter.BeginArray("descendants");
		for (const FTopLevelAssetPath& DescendantPath : SortedDescendants)
		{
			SelectorWriter << UE::CookedScriptPathAliases::GetCookedPath(DescendantPath).ToString();
		}
		SelectorWriter.EndArray();
		SelectorWriter.EndObject();
	}
	SelectorWriter.EndArray();
	SelectorWriter.EndObject();
	Context.AppendOp(TEXT("Engine.SelectorClassHierarchy"), SelectorWriter.Save().AsObject());

	UE_LOGF(LogSelectorFileArtifact, Log, "Emitted Engine.SelectorClassHierarchy with %d parent class(es).", SortedParents.Num());
}

} // namespace UE::Cook
