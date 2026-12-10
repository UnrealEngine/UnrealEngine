// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lore/LoreReviewChoice.h"

#include "CommandLine/CmdLineParameters.h"

TOptional<bool> FLoreReviewChoiceResolver::ReadCommandLine(const FCmdLineParameters& InCmdLine)
{
	if (InCmdLine.Contains(FSubmitToolCmdLine::CreateReview))
	{
		return true;
	}
	if (InCmdLine.Contains(FSubmitToolCmdLine::NoCreateReview))
	{
		return false;
	}
	return TOptional<bool>();
}

FLoreReviewChoice FLoreReviewChoiceResolver::Resolve(const TOptional<bool>& InCommandLine, ESubmitToolPrefChoice InUserPref, bool bInConfigDefault)
{
	FLoreReviewChoice Choice;
	if (InCommandLine.IsSet())
	{
		Choice.bCreateReview = InCommandLine.GetValue();
		Choice.Source = ELoreReviewChoiceSource::CommandLine;
	}
	else if (InUserPref != ESubmitToolPrefChoice::Unset)
	{
		Choice.bCreateReview = InUserPref == ESubmitToolPrefChoice::On;
		Choice.Source = ELoreReviewChoiceSource::UserPrefs;
	}
	else
	{
		Choice.bCreateReview = bInConfigDefault;
		Choice.Source = ELoreReviewChoiceSource::Config;
	}
	return Choice;
}

const TCHAR* FLoreReviewChoiceResolver::GetSourceName(ELoreReviewChoiceSource InSource)
{
	switch (InSource)
	{
	case ELoreReviewChoiceSource::CommandLine:
		return TEXT("command_line");
	case ELoreReviewChoiceSource::UserPrefs:
		return TEXT("user_prefs");
	case ELoreReviewChoiceSource::Config:
	default:
		return TEXT("config");
	}
}
