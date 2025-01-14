// Copyright Epic Games, Inc. All Rights Reserved.

#include "GlobalNamingTokens.h"

#include "NamingTokenContext.h"

#include "Misc/App.h"

#define LOCTEXT_NAMESPACE "GlobalNamingTokens"

FString UGlobalNamingTokens::GlobalNamespace = TEXT("g");

UGlobalNamingTokens::UGlobalNamingTokens()
{
	Namespace = GlobalNamespace;
}

void UGlobalNamingTokens::OnCreateDefaultTokens(TArray<FNamingTokenData>& Tokens)
{
	Tokens.Add({
	LOCTEXT("ProjectName", "Project Name"),
	TEXT("project"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			return FText::FromString(FApp::GetProjectName());
		})
	});
	Tokens.Add({
		LOCTEXT("Year4Digit", "Year (4 digit)"),
		TEXT("yyyy"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context)
		{
			return FText::FromString(FString::Printf(TEXT("%04d"), Context->CurrentDateTime.GetYear()));
		})
	});
	Tokens.Add({
		LOCTEXT("Year2Digit", "Year (2 digit)"),
		TEXT("yy"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			return FText::FromString(FString::Printf(TEXT("%02d"), Context->CurrentDateTime.GetYear() % 100));
		})
	});
	Tokens.Add({
		LOCTEXT("MonthPascalCase", "3-character Month (Pascal Case)"),
		TEXT("Mmm"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			const FString MonthName = Context->CurrentDateTime.ToFormattedString(TEXT("%b"));
			return FText::FromString(MonthName.Left(1).ToUpper() + MonthName.Mid(1).ToLower());
		})
	});
	Tokens.Add({
		LOCTEXT("MonthUpperCase", "3-character Month (UPPERCASE)"),
		TEXT("MMM"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			const FString MonthName = Context->CurrentDateTime.ToFormattedString(TEXT("%b"));
			return FText::FromString(MonthName.ToUpper());
		})
	});
	Tokens.Add({
		LOCTEXT("MonthLowerCase", "3-character Month (lowercase)"),
		TEXT("mmm"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			const FString MonthName = Context->CurrentDateTime.ToFormattedString(TEXT("%b"));
			return FText::FromString(MonthName.ToLower());
		})
	});
	Tokens.Add({
		LOCTEXT("Month2Digit", "Month (2 digit)"),
		TEXT("mm"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			return FText::FromString(FString::Printf(TEXT("%02d"), Context->CurrentDateTime.GetMonth()));
		})
	});
	Tokens.Add({
		LOCTEXT("DayPascalCase", "3-character Day (Pascal Case)"),
		TEXT("Ddd"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			const FString DayName = Context->CurrentDateTime.ToFormattedString(TEXT("%a"));
			return FText::FromString(DayName.Left(1).ToUpper() + DayName.Mid(1).ToLower());
		})
	});

	Tokens.Add({
		LOCTEXT("DayUpperCase", "3-character Day (UPPERCASE)"),
		TEXT("DDD"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			const FString DayName = Context->CurrentDateTime.ToFormattedString(TEXT("%a"));
			return FText::FromString(DayName.ToUpper());
		})
	});

	Tokens.Add({
		LOCTEXT("DayLowerCase", "3-character Day (lowercase)"),
		TEXT("ddd"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			const FString DayName = Context->CurrentDateTime.ToFormattedString(TEXT("%a"));
			return FText::FromString(DayName.ToLower());
		})
	});
	Tokens.Add({
		LOCTEXT("Day2Digit", "Day (2 digit)"),
		TEXT("dd"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			return FText::FromString(FString::Printf(TEXT("%02d"), Context->CurrentDateTime.GetDay()));
		})
	});
	Tokens.Add({
	LOCTEXT("AMPMLowerCase", "am or pm (lowercase)"),
	TEXT("ampm"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			const FString AMPM = Context->CurrentDateTime.ToFormattedString(TEXT("%P"));
			return FText::FromString(AMPM);
		})
	});
	Tokens.Add({
	LOCTEXT("AMPMUpperCase", "AM or PM (UPPERCASE)"),
	TEXT("AMPM"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			const FString AMPM = Context->CurrentDateTime.ToFormattedString(TEXT("%p"));
			return FText::FromString(AMPM);
		})
	});
	Tokens.Add({
	LOCTEXT("Hour12", "Hour (12)"),
	TEXT("12h"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			return FText::FromString(FString::Printf(TEXT("%02d"), Context->CurrentDateTime.GetHour12()));
		})
	});
	Tokens.Add({
	LOCTEXT("Hour24", "Hour (24)"),
	TEXT("24h"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			return FText::FromString(FString::Printf(TEXT("%02d"), Context->CurrentDateTime.GetHour()));
		})
	});
	Tokens.Add({
	LOCTEXT("Minute", "Minute"),
	TEXT("min"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			return FText::FromString(FString::Printf(TEXT("%02d"), Context->CurrentDateTime.GetMinute()));
		})
	});
	Tokens.Add({
	LOCTEXT("Second", "Second"),
	TEXT("sec"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			return FText::FromString(FString::Printf(TEXT("%02d"), Context->CurrentDateTime.GetSecond()));
		})
	});
	Tokens.Add({
	LOCTEXT("Millisecond", "Millisecond"),
	TEXT("ms"),
		FTokenProcessorDelegateNative::CreateLambda([](const TObjectPtr<UNamingTokenContext>& Context) {
			return FText::FromString(FString::Printf(TEXT("%02d"), Context->CurrentDateTime.GetMillisecond()));
		})
	});
}

#undef LOCTEXT_NAMESPACE
