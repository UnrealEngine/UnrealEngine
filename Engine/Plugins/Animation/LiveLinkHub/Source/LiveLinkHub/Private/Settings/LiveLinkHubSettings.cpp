// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveLinkHubSettings.h"

#include "Config/LiveLinkHubFileUtilities.h"
#include "Config/LiveLinkHubTemplateTokens.h"
#include "NamingTokensEditorSubsystem.h"

#include "Editor.h"
#include "UObject/Package.h"

void ULiveLinkHubSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	UObject::PostEditChangeProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULiveLinkHubSettings, FilenameTemplate))
	{
		CalculateExampleOutput();
	}
	else if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULiveLinkHubSettings, NamingTokensClass))
	{
		CreateNamingTokens();
		CalculateExampleOutput();
	}
}

void ULiveLinkHubSettings::CreateNamingTokens()
{
	if (NamingTokensClass)
	{
		NamingTokens = NewObject<ULiveLinkHubNamingTokens>(GetTransientPackage(), NamingTokensClass.Get());
		NamingTokens->CreateDefaultTokens();
	}
	else
	{
		NamingTokens = nullptr;
	}
}

ULiveLinkHubSettings::ULiveLinkHubSettings()
{
	NamingTokensClass = ULiveLinkHubNamingTokens::StaticClass();
}

void ULiveLinkHubSettings::PostInitProperties()
{
	Super::PostInitProperties();
	CreateNamingTokens();
}

void ULiveLinkHubSettings::CalculateExampleOutput()
{
	if (const TObjectPtr<ULiveLinkHubNamingTokens> Tokens = GetDefault<ULiveLinkHubSettings>()->NamingTokens)
	{
		const FNamingTokenResultData TemplateData = GEditor->GetEditorSubsystem<UNamingTokensEditorSubsystem>()->EvaluateTokenString(
			GetDefault<ULiveLinkHubSettings>()->FilenameTemplate,Tokens);
		FilenameOutput = TemplateData.EvaluatedText.ToString();
	}
	else
	{
		FilenameOutput = GetDefault<ULiveLinkHubSettings>()->FilenameTemplate;
	}
}
