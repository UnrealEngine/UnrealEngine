// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModelContextProtocol.h"
#include "ModelContextProtocolClientConfig.h"
#include "ModelContextProtocolSettings.h"

#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"

namespace UE::ModelContextProtocol::Private
{
	TOptional<EModelContextProtocolClient> ParseClientName(const FString& Name)
	{
		if (Name.Equals(TEXT("ClaudeCode"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("Claude"), ESearchCase::IgnoreCase))
		{
			return EModelContextProtocolClient::ClaudeCode;
		}
		if (Name.Equals(TEXT("Cursor"), ESearchCase::IgnoreCase))
		{
			return EModelContextProtocolClient::Cursor;
		}
		if (Name.Equals(TEXT("VSCode"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("Copilot"), ESearchCase::IgnoreCase))
		{
			return EModelContextProtocolClient::VSCode;
		}
		if (Name.Equals(TEXT("Gemini"), ESearchCase::IgnoreCase))
		{
			return EModelContextProtocolClient::Gemini;
		}
		if (Name.Equals(TEXT("Codex"), ESearchCase::IgnoreCase))
		{
			return EModelContextProtocolClient::Codex;
		}
		return {};
	}

	FAutoConsoleCommand CommandGenerateClientConfig = FAutoConsoleCommand(
		TEXT("ModelContextProtocol.GenerateClientConfig"),
		TEXT("Generates MCP client configuration file(s). Usage: ModelContextProtocol.GenerateClientConfig <ClaudeCode|Cursor|VSCode|Gemini|Codex|All>"),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			if (Args.IsEmpty())
			{
				UE_LOGF(LogModelContextProtocol, Warning, "Usage: ModelContextProtocol.GenerateClientConfig <ClaudeCode|Cursor|VSCode|Gemini|Codex|All>");
				return;
			}

			const uint32 Port = GetServerPortNumber();
			const FString UrlPath = GetServerUrlPath();

			if (Args[0].Equals(TEXT("All"), ESearchCase::IgnoreCase))
			{
				const int32 Count = ClientConfiguration::WriteAll(Port, UrlPath);
				UE_LOGF(LogModelContextProtocol, Display, "Generated %d MCP client configuration file(s)", Count);
			}
			else
			{
				TOptional<EModelContextProtocolClient> Client = ParseClientName(Args[0]);
				if (!Client.IsSet())
				{
					UE_LOGF(LogModelContextProtocol, Warning, "Unknown client \"%ls\". Supported: ClaudeCode, Cursor, VSCode, Gemini, Codex, All", *Args[0]);
					return;
				}
				ClientConfiguration::Write(Client.GetValue(), Port, UrlPath);
			}
		}),
		ECVF_Cheat);
}

class FModelContextProtocolEngineModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Install a fresh-read provider so callers of IsToolSearchEnabled() see the current
		// UModelContextProtocolSettings value on every call, not a stale snapshot pushed once
		// at startup. Automation tests mutate the CDO directly and rely on this.
		UE::ModelContextProtocol::SetToolSearchEnabledProvider(
			[]() { return GetDefault<UModelContextProtocolSettings>()->bEnableToolSearch; });

	}

	virtual void ShutdownModule() override
	{
		UE::ModelContextProtocol::SetToolSearchEnabledProvider({});

	}
};

IMPLEMENT_MODULE(FModelContextProtocolEngineModule, ModelContextProtocolEngine);
