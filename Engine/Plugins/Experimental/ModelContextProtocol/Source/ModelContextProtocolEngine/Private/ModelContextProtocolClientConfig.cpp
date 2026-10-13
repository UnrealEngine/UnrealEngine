// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolClientConfig.h"
#include "ModelContextProtocol.h"

#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UE::ModelContextProtocol::Private
{
	struct FClientConfigDescriptor
	{
		FString RelativeFilePath;
		FString ServersRootKey;
		FString UrlFieldName;
		bool bIncludeTypeField = false;
		bool bIsToml = false;
	};

	FClientConfigDescriptor GetClientConfigDescriptor(EModelContextProtocolClient Client)
	{
		switch (Client)
		{
		case EModelContextProtocolClient::ClaudeCode:
			return { TEXT(".mcp.json"), TEXT("mcpServers"), TEXT("url"), /*bIncludeTypeField*/ true };
		case EModelContextProtocolClient::Cursor:
			return { TEXT(".cursor/mcp.json"), TEXT("mcpServers"), TEXT("url") };
		case EModelContextProtocolClient::VSCode:
			return { TEXT(".vscode/mcp.json"), TEXT("servers"), TEXT("url"), /*bIncludeTypeField*/ true };
		case EModelContextProtocolClient::Gemini:
			return { TEXT(".gemini/settings.json"), TEXT("mcpServers"), TEXT("httpUrl") };
		case EModelContextProtocolClient::Codex:
			return { TEXT(".codex/config.toml"), TEXT("mcp_servers"), TEXT("url"), /*bIncludeTypeField*/ false, /*bIsToml*/ true };
		default:
			return {};
		}
	}

	static constexpr const TCHAR* ServerEntryName = UE::ModelContextProtocol::DefaultServerName;
	static constexpr const TCHAR* TraceAnalyzerEntryName = TEXT("unreal-insights");

	bool WriteJsonClientConfiguration(const FString& FilePath, const FClientConfigDescriptor& Descriptor, const FString& ServerUrl, const FString& TraceAnalyzerExePath)
	{
		// Read existing file if present
		TSharedPtr<FJsonObject> RootObject;
		FString ExistingContent;
		if (FFileHelper::LoadFileToString(ExistingContent, *FilePath))
		{
			TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(ExistingContent);
			if (!FJsonSerializer::Deserialize(Reader, RootObject) || !RootObject.IsValid())
			{
				UE_LOGF(LogModelContextProtocol, Warning, "Existing file contains malformed JSON, overwriting: %ls", *FilePath);
				RootObject.Reset();
			}
		}

		if (!RootObject.IsValid())
		{
			RootObject = MakeShared<FJsonObject>();
		}

		// Get or create the servers object under the root key
		const TSharedPtr<FJsonObject>* ExistingServersObject = nullptr;
		TSharedPtr<FJsonObject> ServersObject;
		if (RootObject->TryGetObjectField(Descriptor.ServersRootKey, ExistingServersObject) && ExistingServersObject)
		{
			ServersObject = *ExistingServersObject;
		}
		if (!ServersObject.IsValid())
		{
			ServersObject = MakeShared<FJsonObject>();
		}

		// Create the server entry
		TSharedPtr<FJsonObject> ServerEntry = MakeShared<FJsonObject>();
		if (Descriptor.bIncludeTypeField)
		{
			ServerEntry->SetStringField(TEXT("type"), TEXT("http"));
		}
		ServerEntry->SetStringField(Descriptor.UrlFieldName, ServerUrl);

		ServersObject->SetObjectField(ServerEntryName, ServerEntry);

		/** TODO: This is for shipping 43.00. Clean this up quickly with a generic solution. DO NOT copy this pattern! */
		if (!TraceAnalyzerExePath.IsEmpty())
		{
			TSharedPtr<FJsonObject> TraceAnalyzerEntry = MakeShared<FJsonObject>();
			if (Descriptor.bIncludeTypeField)
			{
				TraceAnalyzerEntry->SetStringField(TEXT("type"), TEXT("stdio"));
			}
			TraceAnalyzerEntry->SetStringField(TEXT("command"), TraceAnalyzerExePath);
			ServersObject->SetObjectField(TraceAnalyzerEntryName, TraceAnalyzerEntry);
		}
		else
		{
			ServersObject->RemoveField(TraceAnalyzerEntryName);
		}

		RootObject->SetObjectField(Descriptor.ServersRootKey, ServersObject);

		// Write with pretty printing
		FString OutputString;
		TSharedRef<TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>> Writer =
			TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>::Create(&OutputString);
		if (!FJsonSerializer::Serialize(RootObject.ToSharedRef(), Writer) || OutputString.IsEmpty())
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Failed to serialize JSON for: %ls", *FilePath);
			return false;
		}

		// Ensure parent directory exists
		const FString Directory = FPaths::GetPath(FilePath);
		if (!FPlatformFileManager::Get().GetPlatformFile().CreateDirectoryTree(*Directory))
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Failed to create directory: %ls", *Directory);
			return false;
		}

		if (FFileHelper::SaveStringToFile(OutputString, *FilePath))
		{
			UE_LOGF(LogModelContextProtocol, Display, "MCP client configuration written to: %ls", *FilePath);
			return true;
		}

		UE_LOGF(LogModelContextProtocol, Warning, "Failed to write MCP client configuration to: %ls", *FilePath);
		return false;
	}

	bool WriteTomlClientConfiguration(const FString& FilePath, const FString& ServerUrl, const FString& TraceAnalyzerExePath)
	{
		if (FPlatformFileManager::Get().GetPlatformFile().FileExists(*FilePath))
		{
			UE_LOGF(LogModelContextProtocol, Error, "Codex configuration already exists at: %ls. TOML format does not support safe upsert — edit manually to add [mcp_servers.%ls].", *FilePath, ServerEntryName);
			return false;
		}

		// Ensure parent directory exists
		const FString Directory = FPaths::GetPath(FilePath);
		if (!FPlatformFileManager::Get().GetPlatformFile().CreateDirectoryTree(*Directory))
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Failed to create directory: %ls", *Directory);
			return false;
		}

		FString TomlContent;
		TomlContent += FString::Printf(TEXT("[mcp_servers.%s]\n"), ServerEntryName);
		TomlContent += FString::Printf(TEXT("url = \"%s\"\n"), *ServerUrl);
		if (!TraceAnalyzerExePath.IsEmpty())
		{
			TomlContent += FString::Printf(TEXT("\n[mcp_servers.%s]\n"), TraceAnalyzerEntryName);
			TomlContent += FString::Printf(TEXT("command = \"%s\"\n"), *TraceAnalyzerExePath);
		}

		if (FFileHelper::SaveStringToFile(TomlContent, *FilePath))
		{
			UE_LOGF(LogModelContextProtocol, Display, "MCP client configuration written to: %ls", *FilePath);
			return true;
		}

		UE_LOGF(LogModelContextProtocol, Warning, "Failed to write MCP client configuration to: %ls", *FilePath);
		return false;
	}
}

namespace UE::ModelContextProtocol::ClientConfiguration
{
	FString GetRootDirectory(const FString& BaseDirectory)
	{
		return BaseDirectory.IsEmpty()
			? (FApp::IsEngineInstalled() ? FPaths::ProjectDir() : FPaths::RootDir())
			: BaseDirectory;
	}

	FString GetRelativePath(EModelContextProtocolClient Client)
	{
		return Private::GetClientConfigDescriptor(Client).RelativeFilePath;
	}

	FString GetFilePath(EModelContextProtocolClient Client, const FString& BaseDirectory)
	{
		const FString RelativePath = GetRelativePath(Client);
		return RelativePath.IsEmpty() ? FString() : FPaths::Combine(GetRootDirectory(BaseDirectory), RelativePath);
	}

	/** TODO: This is for shipping 43.00. Clean this up quickly with a generic solution. DO NOT copy this pattern! */
	FString GetTraceAnalyzerExePath()
	{
		const FString PublicExePath = FPaths::EngineDir() / TEXT("Binaries") / FPlatformProcess::GetBinariesSubdirectory() / TEXT("UnrealInsightsMCP") + FPaths::GetExtension(FPlatformProcess::ExecutablePath(), true);
		if (FPaths::FileExists(PublicExePath))
		{
			return FPaths::ConvertRelativePathToFull(PublicExePath);
		}

		const FString InternalExePath = FPaths::ConvertPath(PublicExePath, FPaths::EPathConversion::Engine_NotForLicensees);
		return FPaths::FileExists(InternalExePath) ? FPaths::ConvertRelativePathToFull(InternalExePath) : FString();
	}

	bool Write(EModelContextProtocolClient Client, uint32 Port, const FString& UrlPath, const FString& BaseDirectory, const FString& TraceAnalyzerExePath)
	{
		const Private::FClientConfigDescriptor Descriptor = Private::GetClientConfigDescriptor(Client);
		if (Descriptor.RelativeFilePath.IsEmpty())
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Unknown MCP client type");
			return false;
		}

		const FString ServerUrl = UE::ModelContextProtocol::FormatServerUrl(Port, UrlPath);
		const FString FilePath = GetFilePath(Client, BaseDirectory);

		if (Descriptor.bIsToml)
		{
			return Private::WriteTomlClientConfiguration(FilePath, ServerUrl, TraceAnalyzerExePath);
		}
		else
		{
			return Private::WriteJsonClientConfiguration(FilePath, Descriptor, ServerUrl, TraceAnalyzerExePath);
		}
	}

	int32 WriteAll(uint32 Port, const FString& UrlPath, const FString& BaseDirectory, const FString& TraceAnalyzerExePath)
	{
		int32 SuccessCount = 0;

		for (uint8 Index = 0; Index < static_cast<uint8>(EModelContextProtocolClient::Count); ++Index)
		{
			if (Write(static_cast<EModelContextProtocolClient>(Index), Port, UrlPath, BaseDirectory, TraceAnalyzerExePath))
			{
				++SuccessCount;
			}
		}

		return SuccessCount;
	}
}
