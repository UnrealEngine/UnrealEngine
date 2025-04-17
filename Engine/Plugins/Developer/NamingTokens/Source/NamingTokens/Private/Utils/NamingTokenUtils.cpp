// Copyright Epic Games, Inc. All Rights Reserved.

#include "Utils/NamingTokenUtils.h"

#include "NamingTokens.h"

#include "Internationalization/LocKeyFuncs.h"
#include "Internationalization/Regex.h"

namespace UE::NamingTokens::Utils::Private
{
	FString GetTokenPatternString()
	{
		return FString::Printf(TEXT(R"(\{\s*((?:[a-zA-Z0-9_]+%s)*[a-zA-Z0-9_]+)\s*\})"), *GetNamespaceDelimiter());
	}
}

UFunction* UE::NamingTokens::Utils::GetProcessTokenFunctionSignature()
{
	UFunction* FunctionSignature = UNamingTokens::StaticClass()->FindFunctionByName(UNamingTokens::GetProcessTokenTemplateFunctionName());
	check(FunctionSignature);
	return FunctionSignature;
}

bool UE::NamingTokens::Utils::ValidateTokenFunction(const UFunction* InFunction)
{
	check(InFunction);
	const UFunction* FunctionSignature = GetProcessTokenFunctionSignature();
	return InFunction->IsSignatureCompatibleWith(FunctionSignature,
				/* Ignore CPF_ReturnParm for inconsistency between native and BP return params. */
				UFunction::GetDefaultIgnoredSignatureCompatibilityFlags() | CPF_ReturnParm)
				&& InFunction->HasAnyFunctionFlags(FUNC_BlueprintCallable)
				&& !InFunction->HasAnyFunctionFlags(FUNC_Private);
}

FString UE::NamingTokens::Utils::CreateFormattedToken(const FNamingTokenData& InToken)
{
	return FString::Printf(TEXT("{%s}"), *InToken.TokenKey);
}

FString UE::NamingTokens::Utils::GetNamespaceDelimiter()
{
	return TEXT(":");
}

TArray<FString> UE::NamingTokens::Utils::GetTokenKeysFromString(const FString& InTokenString)
{
	TSet<FString, FLocKeySetFuncs> Tokens;

	const FString PatternString = Private::GetTokenPatternString();
	const FRegexPattern Pattern(PatternString);
	FRegexMatcher Matcher(Pattern, InTokenString);

	while (Matcher.FindNext())
	{
		FString Token = Matcher.GetCaptureGroup(1);
		Tokens.Add(Token);
	}

	return Tokens.Array();
}

bool UE::NamingTokens::Utils::IsTokenInString(const FString& InTokenKey, const FString& InTokenString)
{
	const FString PatternString = Private::GetTokenPatternString();
	const FRegexPattern Pattern(PatternString);
	FRegexMatcher Matcher(Pattern, InTokenString);

	while (Matcher.FindNext())
	{
		const FString Token = Matcher.GetCaptureGroup(1);
		const FString TokenNoNamespace = RemoveNamespaceFromTokenKey(Token);
		if (TokenNoNamespace.Equals(InTokenKey))
		{
			return true;
		}
	}

	return false;
}

FString UE::NamingTokens::Utils::GetNamespaceFromTokenKey(const FString& InTokenKey)
{
	FString LeftPart, RightPart;
	InTokenKey.Split(GetNamespaceDelimiter(), &LeftPart, &RightPart);

	return LeftPart;
}

FString UE::NamingTokens::Utils::RemoveNamespaceFromTokenKey(const FString& InTokenKey)
{
	FString Result = InTokenKey;
	FString LeftPart, RightPart;
	if (InTokenKey.Split(GetNamespaceDelimiter(), &LeftPart, &RightPart))
	{
		Result = RightPart;
	}
	return Result;
}
