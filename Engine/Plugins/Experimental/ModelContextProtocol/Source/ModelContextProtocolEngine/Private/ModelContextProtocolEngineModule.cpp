// Copyright Epic Games, Inc. All Rights Reserved.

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
				UE_LOG(LogModelContextProtocol, Warning, TEXT("Usage: ModelContextProtocol.GenerateClientConfig <ClaudeCode|Cursor|VSCode|Gemini|Codex|All>"));
				return;
			}

			const uint32 Port = GetServerPortNumber();
			const FString UrlPath = GetServerUrlPath();

			if (Args[0].Equals(TEXT("All"), ESearchCase::IgnoreCase))
			{
				const int32 Count = WriteAllClientConfigurations(Port, UrlPath);
				UE_LOG(LogModelContextProtocol, Display, TEXT("Generated %d MCP client configuration file(s)"), Count);
			}
			else
			{
				TOptional<EModelContextProtocolClient> Client = ParseClientName(Args[0]);
				if (!Client.IsSet())
				{
					UE_LOG(LogModelContextProtocol, Warning, TEXT("Unknown client \"%s\". Supported: ClaudeCode, Cursor, VSCode, Gemini, Codex, All"), *Args[0]);
					return;
				}
				WriteClientConfiguration(Client.GetValue(), Port, UrlPath);
			}
		}),
		ECVF_Cheat);
}

class FModelContextProtocolEngineModule : public IModuleInterface
{
};

IMPLEMENT_MODULE(FModelContextProtocolEngineModule, ModelContextProtocolEngine);
