// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MessageOrigin.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "IMessageContext.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Templates/SharedPointer.h"

namespace UE::Messaging
{
	bool IsSentFromLocalHost(const IMessageContext& Context)
	{
		const TSharedPtr<IMessageContext, ESPMode::ThreadSafe> OriginalContext = Context.GetOriginalContext();
		if (!OriginalContext.IsValid())
		{
			return true;
		}

		// Only the transport's own context knows the peer address. A context that was itself forwarded is a wrapper whose
		// origin cannot be vouched for.
		return !OriginalContext->IsForwarded() && OriginalContext->IsReceivedOverLoopback();
	}

	bool IsRemoteControlAllowed()
	{
		static const bool bAllowed = []()
		{
			// Only top-level switches count. FParse::Param would also match the text inside a quoted value such as
			// -ExecCmds="... -Messaging", which is not the user asking for this process to be reachable.
			TArray<FString> Tokens;
			TArray<FString> Switches;
			FCommandLine::Parse(FCommandLine::Get(), Tokens, Switches);
			const bool bOptedInOnCommandLine = Switches.ContainsByPredicate([](const FString& Switch)
			{
				return Switch.Equals(TEXT("Messaging"), ESearchCase::IgnoreCase) || Switch.Equals(TEXT("MessagingAllowRemoteControl"), ESearchCase::IgnoreCase);
			});
			if (bOptedInOnCommandLine)
			{
				return true;
			}

			bool bAllowedByConfig = false;
			if (GConfig != nullptr)
			{
				GConfig->GetBool(TEXT("Messaging"), TEXT("bAllowRemoteControl"), bAllowedByConfig, GEngineIni);
			}
			return bAllowedByConfig;
		}();

		return bAllowed;
	}
}
