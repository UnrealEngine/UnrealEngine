// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaSoundDiscoveryToolset.h"

#include "Kismet/KismetSystemLibrary.h"
#include "MetaSoundToolsetLibrary.h"
#include "MetaSoundToolsetUtils.h"
#include "MetasoundEditorSubsystem.h"

namespace UE::MetaSoundToolset::Private
{
	/**
	 * True when every term appears in the type's name or display name. Terms are already lowercase.
	 * Substring, not the tiered ranking node classes get: a data type has nothing else to rank on.
	 */
	static bool MatchesDataTypeTerms(const FMetaSoundToolsetDataTypeInfo& Info, const TArray<FString>& Terms)
	{
		if (Terms.IsEmpty())
		{
			return true;
		}

		const FString Name = Info.TypeName.ToString().ToLower();
		const FString DisplayName = Info.DisplayName.ToLower();
		for (const FString& Term : Terms)
		{
			if (!Name.Contains(Term, ESearchCase::CaseSensitive)
				&& !DisplayName.Contains(Term, ESearchCase::CaseSensitive))
			{
				return false;
			}
		}
		return true;
	}
}

bool UMetaSoundDiscoveryToolset::IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	// Every tool here serves placing nodes, which a restricted editor withholds.
	return Super::IsToolsetHidden_Implementation(Provider) || UE::MetaSoundToolset::IsRestrictedMode();
}

UMetaSoundNodeClassSearchAsyncResult* UMetaSoundDiscoveryToolset::FindNodeClasses(
	const FString& Pattern,
	const TArray<FString>& Inputs,
	const TArray<FString>& Outputs,
	bool bIncludeNonAddable,
	int32 MaxResults,
	int32 FirstResult,
	int32 MaxPerGroup)
{
	return UMetaSoundEditorSubsystem::GetConstChecked().FindNodeClasses(
		Pattern, Inputs, Outputs, bIncludeNonAddable, MaxResults, FirstResult, MaxPerGroup);
}

FMetaSoundNodeClassPins UMetaSoundDiscoveryToolset::DescribeNodeClass(
	const FString& Namespace, const FString& Name, const FString& Variant)
{
	return UMetaSoundEditorSubsystem::GetConstChecked().DescribeNodeClass(
		FMetasoundFrontendClassName(FName(*Namespace), FName(*Name), FName(*Variant)));
}

TArray<FMetasoundFrontendVersion> UMetaSoundDiscoveryToolset::FindInterfaces()
{
	return UE::MetaSoundToolset::Library::GetInterfaces();
}

TArray<UE::MetaSoundToolset::FMetaSoundToolsetDataTypeInfo> UMetaSoundDiscoveryToolset::FindDataTypes(
	const FString& Pattern)
{
	using namespace UE::MetaSoundToolset;

	const FString Lowered = Pattern.ToLower();

	TArray<FString> Terms;
	Lowered.ParseIntoArrayWS(Terms);

	TArray<FMetaSoundToolsetDataTypeInfo> All = Library::GetDataTypeInfos();
	TArray<FMetaSoundToolsetDataTypeInfo> Results;
	Results.Reserve(All.Num());
	for (FMetaSoundToolsetDataTypeInfo& Info : All)
	{
		if (Private::MatchesDataTypeTerms(Info, Terms))
		{
			Results.Add(MoveTemp(Info));
		}
	}

	// Exact name leads because terms match as substrings: without it "waveasset" buries the type
	// actually named among WaveAsset:Array and friends, in whatever order the registry held them.
	const FString ExactName = Lowered.TrimStartAndEnd();
	Results.Sort([&ExactName](const FMetaSoundToolsetDataTypeInfo& A, const FMetaSoundToolsetDataTypeInfo& B)
	{
		const bool bAExact = A.TypeName.ToString().ToLower() == ExactName;
		const bool bBExact = B.TypeName.ToString().ToLower() == ExactName;
		if (bAExact != bBExact)
		{
			return bAExact;
		}
		return A.TypeName.LexicalLess(B.TypeName);
	});

	return Results;
}

TArray<FName> UMetaSoundDiscoveryToolset::FindRegisteredPages()
{
	return UE::MetaSoundToolset::Library::GetProjectPages();
}
