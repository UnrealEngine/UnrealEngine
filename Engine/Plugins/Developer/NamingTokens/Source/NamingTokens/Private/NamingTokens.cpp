// Copyright Epic Games, Inc. All Rights Reserved.

#include "NamingTokens.h"

#include "NamingTokenContext.h"
#include "NamingTokensLog.h"
#include "Utils/NamingTokenUtils.h"

#include "Internationalization/Regex.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "NamingTokens"

UNamingTokens::UNamingTokens()
{
	NamingTokenContextClass = UNamingTokenContext::StaticClass();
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
	const FNamingTokenResultData ResultData = EvaluateTokenString(TestTokenInput.ToString());
	TestTokenResult = ResultData.EvaluatedText;
}
#endif

void UNamingTokens::OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens)
{
}

FNamingTokenResultData UNamingTokens::EvaluateTokenString(const FString& InTokenString)
{
	FNamingTokenResultData Result;
	Result.OriginalString = InTokenString;

	const FString RawTokenString = PreProcessTokenString(InTokenString);
	FText FormattedText = FText::FromString(RawTokenString);

	const TObjectPtr<UNamingTokenContext> Context = CreateContext();
	
	for (const FNamingTokenData& Token : GetDefaultTokens())
	{
		TryProcessToken(Token,Context, FormattedText);
	}

	for (const FNamingTokenData& Token : CustomTokens)
	{
		TryProcessToken(Token,Context, FormattedText);
	}

	Result.EvaluatedText = FormattedText;
	FString FormattedString = FormattedText.ToString();

	// Split folder path and file name.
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
	
	return Result;
}

FString UNamingTokens::CreateFormattedToken(const FNamingTokenData& InToken) const
{
	return FString::Printf(TEXT("{%s}"), *InToken.TokenKey);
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

UNamingTokenContext* UNamingTokens::CreateContext_Implementation() const
{
	const UClass* ContextClass = NamingTokenContextClass.LoadSynchronous();
	if (!ContextClass)
	{
		ContextClass = UNamingTokenContext::StaticClass();
	}
	
	TObjectPtr<UNamingTokenContext> Context = NewObject<UNamingTokenContext>(GetTransientPackage(), ContextClass);
	Context->CurrentDateTime = FDateTime::Now();

	return Context;
}

FString UNamingTokens::PreProcessTokenString(const FString& InTokenString) const
{
	return InTokenString;
}

FString UNamingTokens::RemoveNamespaceFromTokenString(const FString& InTokenString) const
{
	// Build the regex pattern to match {namespace.token}
	if (Namespace.IsEmpty())
	{
		return InTokenString;
	}
	const FString PatternString = FString::Printf(TEXT(R"(\{\s*%s\.([a-zA-Z0-9_]+)\s*\})"), *Namespace);
	const FRegexPattern Pattern(PatternString);

	FRegexMatcher Matcher(Pattern, InTokenString);

	FString ProcessedText = InTokenString;
	while (Matcher.FindNext())
	{
		// Get the token part of {namespace.token}
		FString Token = Matcher.GetCaptureGroup(1);

		// Replace {namespace.token} with {token}
		const FString FullMatch = Matcher.GetCaptureGroup(0);
		ProcessedText = ProcessedText.Replace(*FullMatch, *FString::Printf(TEXT("{%s}"), *Token));
	}

	return ProcessedText;
}

bool UNamingTokens::TryProcessToken(const FNamingTokenData& InToken, UNamingTokenContext* InContext, FText& InOutFormattedText)
{
	const FString FormattedToken = *CreateFormattedToken(InToken);

	FText ProcessedToken = FText::GetEmpty();

	if (UFunction* BlueprintFunction = FindBlueprintFunctionForToken(InToken))
	{
		struct FFunctionParams
		{
			UNamingTokenContext* Input;
			FText ReturnValue;
		} Params;
		Params.Input = InContext;
		this->ProcessEvent(BlueprintFunction, &Params);
		ProcessedToken = Params.ReturnValue;
	}
	else if (InToken.TokenProcessorNative.IsBound())
	{
		ProcessedToken = InToken.TokenProcessorNative.Execute(InContext);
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
