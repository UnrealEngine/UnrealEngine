// Copyright Epic Games, Inc. All Rights Reserved.

#include "CineAssemblyNamingTokens.h"

#include "NamingTokensEngineSubsystem.h"

#include "Algo/IndexOf.h"

#define LOCTEXT_NAMESPACE "CineAssemblyNamingTokens"

FString UCineAssemblyNamingTokens::TokenNamespace = TEXT("cat");

FText UCineAssemblyNamingTokens::GetResolvedText(const FString& InStringToEvaluate, UCineAssembly* InAssembly)
{
	UCineAssemblyNamingTokensContext* NamingTokenContext = NewObject<UCineAssemblyNamingTokensContext>();
	NamingTokenContext->Assembly = InAssembly;

	FNamingTokenFilterArgs FilterArgs;
	FilterArgs.AdditionalNamespacesToInclude.Add(TokenNamespace);

	UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
	FNamingTokenResultData Result = NamingTokensSubsystem->EvaluateTokenString(InStringToEvaluate, FilterArgs, { NamingTokenContext });

	return Result.EvaluatedText;
}

UCineAssemblyNamingTokens::UCineAssemblyNamingTokens()
{
	Namespace = TokenNamespace;
}

void UCineAssemblyNamingTokens::OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens)
{
	Super::OnCreateDefaultTokens(Tokens);

	auto AssemblyNameTokenFunc = [](TWeakObjectPtr<UCineAssembly> InAssembly) -> FText
		{
			if (InAssembly.IsValid())
			{
				return InAssembly->AssemblyName.Resolved;
			}
			return FText::GetEmpty();
		};

	auto SchemaTokenFunc = [](TWeakObjectPtr<UCineAssembly> InAssembly) -> FText
		{
			if (InAssembly.IsValid())
			{
				if (const UCineAssemblySchema* Schema = InAssembly->GetSchema())
				{
					return FText::FromString(Schema->SchemaName);
				}
			}
			return FText::GetEmpty();
		};

	auto LevelTokenFunc = [](TWeakObjectPtr<UCineAssembly> InAssembly) -> FText
		{
			if (InAssembly.IsValid() && InAssembly->Level.IsValid())
			{
				return FText::FromString(InAssembly->Level.GetAssetName());
			}
			return FText::GetEmpty();
		};

	FNamingTokenData AssemblyNameToken;
	AssemblyNameToken.TokenKey = TEXT("assembly");
	AssemblyNameToken.DisplayName = LOCTEXT("AssemblyNameToken", "Assembly Name");
	AssemblyNameToken.TokenProcessorNative.BindLambda([this, AssemblyNameTokenFunc]() { return ExecuteTokenFunc(AssemblyNameTokenFunc); });

	FNamingTokenData SchemaToken;
	SchemaToken.TokenKey = TEXT("schema");
	SchemaToken.DisplayName = LOCTEXT("SchemaToken", "Base Schema");
	SchemaToken.TokenProcessorNative.BindLambda([this, SchemaTokenFunc]() { return ExecuteTokenFunc(SchemaTokenFunc); });

	FNamingTokenData LevelToken;
	LevelToken.TokenKey = TEXT("level");
	LevelToken.DisplayName = LOCTEXT("TargetLevelTokenName", "Target Level");
	LevelToken.TokenProcessorNative.BindLambda([this, LevelTokenFunc]() { return ExecuteTokenFunc(LevelTokenFunc); });

	Tokens.Add(AssemblyNameToken);
	Tokens.Add(SchemaToken);
	Tokens.Add(LevelToken);
}

void UCineAssemblyNamingTokens::OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData)
{
	Super::OnPreEvaluate_Implementation(InEvaluationData);

	UCineAssemblyNamingTokensContext* MatchingContext = nullptr;
	InEvaluationData.Contexts.FindItemByClass<UCineAssemblyNamingTokensContext>(&MatchingContext);
	Context = MatchingContext;
}

void UCineAssemblyNamingTokens::OnPostEvaluate_Implementation()
{
	Super::OnPostEvaluate_Implementation();
	Context = nullptr;
}

void UCineAssemblyNamingTokens::AddMetadataToken(const FString& InTokenKey)
{
	// If the token already exists, remove it, and replace it with the new one
	const int32 TokenIndex = Algo::IndexOfBy(CustomTokens, InTokenKey, &FNamingTokenData::TokenKey);
	if (CustomTokens.IsValidIndex(TokenIndex))
	{
		CustomTokens.RemoveAt(TokenIndex);
	}

	auto MetadataTokenFunc = [InTokenKey](TWeakObjectPtr<UCineAssembly> InAssembly) -> FText
		{
			if (InAssembly.IsValid())
			{
				FString ValueString;
				if (InAssembly->GetMetadataAsString(InTokenKey, ValueString))
				{
					return FText::FromString(ValueString);
				}
			}

			return FText::GetEmpty();
		};

	FNamingTokenData NewToken;
	NewToken.TokenKey = InTokenKey;
	NewToken.DisplayName = FText::Format(LOCTEXT("MetadataTokenDisplayName", "{0} Metadata"), FText::FromString(InTokenKey));
	NewToken.TokenProcessorNative.BindLambda([this, MetadataTokenFunc]() { return ExecuteTokenFunc(MetadataTokenFunc); });

	CustomTokens.Add(NewToken);
}

FText UCineAssemblyNamingTokens::ExecuteTokenFunc(TFunction<FText(TWeakObjectPtr<UCineAssembly>)> TokenFunc)
{
	// Try evaluating the token function using the assembly from the context.
	if (Context)
	{
		return TokenFunc(Context->Assembly);
	}

	// Cannot evaluate token function without a valid assembly
	return FText::GetEmpty();
}

#undef LOCTEXT_NAMESPACE
