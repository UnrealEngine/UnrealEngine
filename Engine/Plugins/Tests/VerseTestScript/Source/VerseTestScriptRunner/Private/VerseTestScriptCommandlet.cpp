// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseTestScriptCommandlet.h"

#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "VerseTestScriptHost.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTestScriptCommandlet)

IMPLEMENT_MODULE(FDefaultModuleImpl, VerseTestScriptRunner)

UVerseTestScriptCommandlet::UVerseTestScriptCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UVerseTestScriptCommandlet::Main(const FString& Params)
{
	TArray<FString> Args;
	const TCHAR* Cursor = *Params;
	FString Token;
	while (FParse::Token(Cursor, Token, false))
	{
		if (Token.StartsWith(TEXT("-run="), ESearchCase::IgnoreCase) || Token.EndsWith(TEXT(".uproject"), ESearchCase::IgnoreCase))
		{
			continue;
		}
		Args.Add(Token);
	}

	const size_t NumErrors = UE::VerseTestScript::RunHosted(MoveTemp(Args));
	UE_LOGF(LogTemp, Display, "VerseTestScript finished with %llu error(s).", static_cast<uint64>(NumErrors));
	return NumErrors != 0 ? 1 : 0;
}
