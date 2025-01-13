// Copyright Epic Games, Inc. All Rights Reserved.

#include "NamingTokensEditorSubsystem.h"

#include "NamingTokens.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetDataTagMap.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/Blueprint.h"
#include "Internationalization/Regex.h"
#include "Misc/PackageName.h"

UNamingTokens* UNamingTokensEditorSubsystem::GetNamingTokens(const FString& InNamespace) const
{
	auto LoadNamingToken = [this, &InNamespace](const TSoftClassPtr<UNamingTokens>& InTokensClass) -> UNamingTokens*
	{
		if (const UClass* Class = InTokensClass.LoadSynchronous())
		{
			UNamingTokens* NamingTokensCDO = Class->GetDefaultObject<UNamingTokens>();
			if (ensure(NamingTokensCDO->GetNamespace() == InNamespace))
			{
				LoadedNamingTokens.Add(InNamespace, InTokensClass);
			}
			return NamingTokensCDO;
		}
		return nullptr;
	};

	// Check cache.
	if (const TSoftClassPtr<UNamingTokens>* Tokens = LoadedNamingTokens.Find(InNamespace))
	{
		if (UNamingTokens* CachedTokens = LoadNamingToken(*Tokens))
		{
			return CachedTokens;
		}
	}

	const UClass* TargetClass = UNamingTokens::StaticClass();
	
	// Check native classes.
	{
		constexpr EClassFlags InvalidClassFlags = CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_Abstract;

		TArray<UClass*> DerivedClasses;
		GetDerivedClasses(TargetClass, DerivedClasses);
		for (const UClass* DerivedClass : DerivedClasses)
		{
			if (DerivedClass->IsNative()
				&& DerivedClass->IsChildOf(TargetClass)
				&& !DerivedClass->HasAnyClassFlags(InvalidClassFlags)
				&& !DerivedClass->GetName().StartsWith(TEXT("SKEL_"))
				&& !DerivedClass->GetName().StartsWith(TEXT("REINST_"))
				&& DerivedClass->GetDefaultObject<UNamingTokens>()->GetNamespace() == InNamespace)
			{
				return LoadNamingToken(DerivedClass);
			}
		}
	}

	// Check blueprint classes.
	// NOTE: We may want to use OnAssetAdded and cache the asset or load the class then.  
	{
		const FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		const IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		FARFilter Filter;
		Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
		Filter.bRecursiveClasses = true;
		Filter.bRecursivePaths = true;

		TArray<FAssetData> BlueprintAssets;
		AssetRegistry.GetAssets(Filter, BlueprintAssets);

		TSet<FTopLevelAssetPath> DerivedClassNames;
		AssetRegistry.GetDerivedClassNames({ TargetClass->GetClassPathName() }, {}, DerivedClassNames);

		for (const FAssetData& AssetData : BlueprintAssets)
		{
			// Narrow down to only our assets.
			const FAssetDataTagMapSharedView::FFindTagResult Result = AssetData.TagsAndValues.FindTag(TEXT("GeneratedClass"));
			if (Result.IsSet())
			{
				const FString& GeneratedClassPathPtr = Result.GetValue();
				const FTopLevelAssetPath ClassObjectPath(FPackageName::ExportTextPathToObjectPath(*GeneratedClassPathPtr));

				if (DerivedClassNames.Contains(ClassObjectPath))
				{
					// Now check for the namespace match.
					FString FoundNamespace;
					if (AssetData.GetTagValue(UNamingTokens::GetNamespacePropertyName(), FoundNamespace))
					{
						const TSoftClassPtr<UNamingTokens> SoftClassPath(ClassObjectPath.ToString());
						return LoadNamingToken(SoftClassPath);
					}
				}
			}
		}
	}

	return nullptr;
}

FNamingTokenResultData UNamingTokensEditorSubsystem::EvaluateTokenString(const FString& InTokenString, FNamingTokenFilterArgs InFilter)
{
	FNamingTokenResultData Result;

	FText ProcessedTokenText = FText::FromString(InTokenString);
	Result.EvaluatedText = ProcessedTokenText; // Set so we always have something in case no tokens were evaluated.

	TSet<FString> Namespaces = GetNamingTokenNamespacesFromString(InTokenString, InFilter);
	Namespaces.Append(InFilter.NamespacesToInclude); // Tokens could have been written without the namespace but should still be scoped to the filter.
	
	for (const FString& Namespace : Namespaces)
	{
		if (UNamingTokens* NamingTokens = GetNamingTokens(Namespace))
		{
			Result = NamingTokens->EvaluateTokenString(ProcessedTokenText.ToString());
			ProcessedTokenText = Result.EvaluatedText;
		}
	}

	Result.OriginalString = InTokenString;
	
	return Result;
}

FNamingTokenResultData UNamingTokensEditorSubsystem::EvaluateTokenString(const FString& InTokenString, const UNamingTokens* InNamingTokens, bool bIncludeGlobal)
{
	return EvaluateTokenString(InTokenString, { { InNamingTokens->GetNamespace() }, bIncludeGlobal });
}

void UNamingTokensEditorSubsystem::RegisterGlobalNamespace(const FString& InNamespace)
{
	GlobalNamespaces.Add(InNamespace);
}

void UNamingTokensEditorSubsystem::UnregisterGlobalNamespace(const FString& InNamespace)
{
	GlobalNamespaces.Remove(InNamespace);
}

TSet<FString> UNamingTokensEditorSubsystem::GetNamingTokenNamespacesFromString(const FString& InTokenString, const FNamingTokenFilterArgs& InFilter) const
{
	TSet<FString> Namespaces;

	const FRegexPattern Pattern(R"(\{\s*([a-zA-Z0-9_]+)\.[a-zA-Z0-9_]+\s*\})");
	FRegexMatcher Matcher(Pattern, InTokenString);
	
	while (Matcher.FindNext())
	{
		// Get the first capture group (namespace)
		const FString Namespace = Matcher.GetCaptureGroup(1);

		if (InFilter.NamespacesToInclude.IsEmpty() || InFilter.NamespacesToInclude.Contains(Namespace))
		{
			Namespaces.Add(Namespace);
		}
	}

	// Add any global namespaces.
	if (InFilter.bIncludeGlobal)
	{
		Namespaces.Append(GlobalNamespaces);
	}
	
	return Namespaces;	
}

FString UNamingTokensEditorSubsystem::GetFormattedTokensStringForDisplay(const FNamingTokenFilterArgs& InFilter) const
{
	TSet<FString> Namespaces = TSet<FString>(InFilter.NamespacesToInclude);

	if (InFilter.bIncludeGlobal)
	{
		Namespaces.Append(GlobalNamespaces.Array());
	}

	FString Result;

	for (const FString& Namespace : Namespaces)
	{
		if (const UNamingTokens* NamingTokens = GetNamingTokens(Namespace))
		{
			Result += NamingTokens->GetFormattedTokensStringForDisplay();
		}
	}

	return Result;
}
