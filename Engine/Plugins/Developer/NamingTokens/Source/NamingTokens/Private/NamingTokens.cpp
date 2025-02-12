// Copyright Epic Games, Inc. All Rights Reserved.

#include "NamingTokens.h"

#include "NamingTokensEvaluationData.h"
#include "NamingTokensLog.h"
#include "Utils/NamingTokenUtils.h"

#include "Engine/Engine.h"
#include "Internationalization/Regex.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "NamingTokens"

UNamingTokens::UNamingTokens()
{
}

void UNamingTokens::PostInitProperties()
{
	UObject::PostInitProperties();
	CreateDefaultTokens();
}

void UNamingTokens::CreateDefaultTokens()
{
	DefaultTokens.Empty();
	OnCreateDefaultTokens(DefaultTokens);
}

#if WITH_EDITOR
void UNamingTokens::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UNamingTokens, TestTokenInput))
	{
		EvaluateTestToken();
	}
}

void UNamingTokens::EvaluateTestToken()
{
	const FNamingTokenResultData ResultData = EvaluateTokenText(TestTokenInput);
	TestTokenResult = ResultData.EvaluatedText;
}
#endif

void UNamingTokens::OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens)
{
}

FNamingTokenResultData UNamingTokens::EvaluateTokenText(const FText& InTokenText)
{
	return EvaluateTokenText(InTokenText, FNamingTokensEvaluationData());
}

FNamingTokenResultData UNamingTokens::EvaluateTokenText(const FText& InTokenText, const FNamingTokensEvaluationData& InEvaluationData)
{
	PreEvaluate(InEvaluationData);
	
	FNamingTokenResultData Result;
	Result.OriginalText = InTokenText;

	FText FormattedText = InTokenText;
	{
		for (const FNamingTokenData& Token : GetDefaultTokens())
		{
			TryProcessToken(Token, FormattedText);
		}

		for (const FNamingTokenData& Token : CustomTokens)
		{
			TryProcessToken(Token, FormattedText);
		}
	}
	Result.EvaluatedText = FormattedText;
	
	// Split folder path and file name.
	FString FormattedString = FormattedText.ToString();
	int32 LastSlashIndex;
	if (FormattedString.FindLastChar('/', LastSlashIndex))
	{
		Result.FolderPath = FormattedString.Left(LastSlashIndex);
		if (Result.FolderPath.StartsWith("/"))
		{
			Result.FolderPath.RemoveFromStart("/");
		}
		Result.FileName = FormattedString.Mid(LastSlashIndex + 1);
	}
	else
	{
		Result.FolderPath = TEXT("");
		Result.FileName = FormattedString;
	}

	PostEvaluate();
	
	return Result;
}

FString UNamingTokens::GetFormattedTokensStringForDisplay() const
{
	FString FormattedTokensString;

	for (const FNamingTokenData& Token : GetDefaultTokens())
	{
		FormattedTokensString += FString::Printf(TEXT("%s - %s\n"),
			*CreateFormattedToken(Token), *Token.DisplayName.ToString());
	}

	for (const FNamingTokenData& Token : CustomTokens)
	{
		FormattedTokensString += FString::Printf(TEXT("%s - %s\n"),
			*CreateFormattedToken(Token), *Token.DisplayName.ToString());
	}
	
	return FormattedTokensString;
}

const TArray<FNamingTokenData>& UNamingTokens::GetDefaultTokens() const
{
	// For now we return the instance version, but we could potentially return the CDO's version.
	return DefaultTokens;
}

const TArray<FNamingTokenData>& UNamingTokens::GetCustomTokens() const
{
	return CustomTokens;
}

TArray<FNamingTokenData> UNamingTokens::GetAllTokens() const
{
	TArray<FNamingTokenData> AllTokens;
	AllTokens.Reserve(DefaultTokens.Num() + CustomTokens.Num());
	AllTokens.Append(DefaultTokens);
	AllTokens.Append(CustomTokens);
	return AllTokens;
}

FDateTime UNamingTokens::GetCurrentDateTime_Implementation() const
{
	return CurrentEvaluationData.CurrentDateTime;
}

void UNamingTokens::PreEvaluate(const FNamingTokensEvaluationData& InEvaluationData)
{
	CurrentEvaluationData = InEvaluationData;
	OnPreEvaluate(InEvaluationData);
}

void UNamingTokens::PostEvaluate()
{
	OnPostEvaluate();
}

void UNamingTokens::OnPreEvaluate_Implementation(const FNamingTokensEvaluationData& InEvaluationData)
{
}

void UNamingTokens::OnPostEvaluate_Implementation()
{
}

bool UNamingTokens::TryProcessToken(const FNamingTokenData& InToken, FText& InOutFormattedText)
{
	const FString FormattedToken = *CreateFormattedToken(InToken);

	FText ProcessedToken = FText::GetEmpty();

	if (UFunction* BlueprintFunction = FindBlueprintFunctionForToken(InToken))
	{
		struct FFunctionParams
		{
			FText ReturnValue;
		} Params;
		this->ProcessEvent(BlueprintFunction, &Params);
		ProcessedToken = Params.ReturnValue;
	}
	else if (InToken.TokenProcessorNative.IsBound())
	{
		ProcessedToken = InToken.TokenProcessorNative.Execute();
	}
	else
	{
		UE_LOG(LogNamingTokens, Error, TEXT("Could not find function process for token %s"), *FormattedToken);
		return false;
	}
		
	FFormatNamedArguments Args;
	Args.Add(InToken.TokenKey, ProcessedToken);
	Args.Add(FString::Printf(TEXT("%s.%s"), *GetNamespace(), *InToken.TokenKey), ProcessedToken);

	InOutFormattedText = FText::Format(InOutFormattedText, Args);
	return true;
}

FString UNamingTokens::CreateFormattedToken(const FNamingTokenData& InToken) const
{
	return FString::Printf(TEXT("{%s}"), *InToken.TokenKey);
}

UFunction* UNamingTokens::FindBlueprintFunctionForToken(const FNamingTokenData& InTokenData) const
{
	const FName FunctionName = InTokenData.FunctionName;
	if (UFunction* Function = GetClass()->FindFunctionByName(FunctionName))
	{
		if (UE::NamingTokens::Utils::Private::ValidateTokenFunction(Function))
		{
			return Function;
		}
		
		UE_LOG(LogNamingTokens, Warning,
			TEXT("Token processor function '%s' found for token '%s', but it doesn't have the correct signature"),
			*FunctionName.ToString(), *InTokenData.TokenKey);
	}

	return nullptr;
}

#undef LOCTEXT_NAMESPACE
