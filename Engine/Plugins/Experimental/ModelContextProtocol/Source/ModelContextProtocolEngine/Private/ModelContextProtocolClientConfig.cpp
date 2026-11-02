// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolClientConfig.h"
#include "ModelContextProtocol.h"

#include "Containers/Array.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h" // UE59 (MCP-11)
#include "Misc/Parse.h" // UE59 (MCP-11)
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ModelContextProtocolUE59Access.h" // UE59 (MCP-14)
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
	using namespace UE::ModelContextProtocol::ClientConfiguration;

	TArray<FServerConfiguration> RegisteredServerConfigurations;

	// UE59 (MCP-14): when the server needs the bearer token, the default entry launches the stdio bridge
	// (Extras/Tools/ue_mcp_bridge.py with the engine's own Python), which reads the token from the instance record. No
	// token is ever written into a client configuration file (those often live under source control).
	TArray<FString> UE59BridgeArgs;

	bool UE59MakeBridgeEntry(uint32 Port, const FString& UrlPath, FString& OutCommand, TArray<FString>& OutArgs)
	{
		if (!UE::ModelContextProtocol::UE59::IsTokenRequiredForClients(Port))
		{
			return false;
		}
#if PLATFORM_WINDOWS
		const TCHAR* PythonRelative = TEXT("Binaries/ThirdParty/Python3/Win64/python.exe");
#elif PLATFORM_MAC
		const TCHAR* PythonRelative = TEXT("Binaries/ThirdParty/Python3/Mac/bin/python3");
#else
		const TCHAR* PythonRelative = TEXT("Binaries/ThirdParty/Python3/Linux/bin/python3");
#endif
		OutCommand = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EngineDir(), PythonRelative));
		OutArgs = { FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::EnginePluginsDir(), TEXT("Experimental/ModelContextProtocol/Extras/Tools/ue_mcp_bridge.py"))) };
		if (FPaths::IsProjectFilePathSet())
		{
			OutArgs.Append({ TEXT("--project"), FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()), TEXT("--port"), FString::FromInt(Port) });
		}
		else
		{
			OutArgs.Append({ TEXT("--url"), UE::ModelContextProtocol::FormatServerUrl(Port, UrlPath) });
		}
		return true;
	}

	TArray<FServerConfiguration> BuildServerConfigurations(uint32 Port, const FString& UrlPath)
	{
		check(IsInGameThread());
		TArray<FServerConfiguration> ServerConfigurations = RegisteredServerConfigurations;
		FString BridgeCommand;
		UE59BridgeArgs.Reset();
		if (UE59MakeBridgeEntry(Port, UrlPath, BridgeCommand, UE59BridgeArgs)) // UE59 (MCP-14)
		{
			ServerConfigurations.Insert({ ServerEntryName, BridgeCommand, FString() }, 0);
		}
		else
		{
			ServerConfigurations.Insert({ ServerEntryName, FString(), UE::ModelContextProtocol::FormatServerUrl(Port, UrlPath) }, 0);
		}
		return ServerConfigurations;
	}

	FString QuoteTomlString(const FString& Value)
	{
		FString Quoted = TEXT("\"");
		for (TCHAR Character : Value)
		{
			switch (Character)
			{
			case TEXT('"'): Quoted += TEXT("\\\""); break;
			case TEXT('\\'): Quoted += TEXT("\\\\"); break;
			case TEXT('\b'): Quoted += TEXT("\\b"); break;
			case TEXT('\t'): Quoted += TEXT("\\t"); break;
			case TEXT('\n'): Quoted += TEXT("\\n"); break;
			case TEXT('\f'): Quoted += TEXT("\\f"); break;
			case TEXT('\r'): Quoted += TEXT("\\r"); break;
			default:
				if (Character < 0x20 || Character == 0x7f)
				{
					Quoted += FString::Printf(TEXT("\\u%04X"), static_cast<uint32>(Character));
				}
				else
				{
					Quoted.AppendChar(Character);
				}
				break;
			}
		}
		Quoted += TEXT("\"");
		return Quoted;
	}

	bool WriteJsonClientConfiguration(const FString& FilePath, const FClientConfigDescriptor& Descriptor, const TArray<FServerConfiguration>& ServerConfigurations)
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
		for (const FServerConfiguration& ServerConfiguration : ServerConfigurations)
		{
			if (ServerConfiguration.Command.IsEmpty() && ServerConfiguration.Url.IsEmpty())
			{
				ServersObject->RemoveField(ServerConfiguration.Name);
				continue;
			}
			TSharedPtr<FJsonObject> ServerEntry = MakeShared<FJsonObject>();
			if (Descriptor.bIncludeTypeField)
			{
				ServerEntry->SetStringField(TEXT("type"), ServerConfiguration.Url.IsEmpty() ? TEXT("stdio") : TEXT("http"));
			}
			ServerEntry->SetStringField(ServerConfiguration.Url.IsEmpty() ? TEXT("command") : Descriptor.UrlFieldName, ServerConfiguration.Url.IsEmpty() ? ServerConfiguration.Command : ServerConfiguration.Url);
			if (ServerConfiguration.Name == ServerEntryName && ServerConfiguration.Url.IsEmpty() && !UE59BridgeArgs.IsEmpty()) // UE59 (MCP-14)
			{
				TArray<TSharedPtr<FJsonValue>> Args;
				for (const FString& Arg : UE59BridgeArgs)
				{
					Args.Add(MakeShared<FJsonValueString>(Arg));
				}
				ServerEntry->SetArrayField(TEXT("args"), Args);
			}
			ServersObject->SetObjectField(ServerConfiguration.Name, ServerEntry);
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

		if (FFileHelper::SaveStringToFile(OutputString, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOGF(LogModelContextProtocol, Display, "MCP client configuration written to: %ls", *FilePath);
			return true;
		}

		UE_LOGF(LogModelContextProtocol, Warning, "Failed to write MCP client configuration to: %ls", *FilePath);
		return false;
	}

	bool WriteTomlClientConfiguration(const FString& FilePath, const TArray<FServerConfiguration>& ServerConfigurations)
	{
		if (FPlatformFileManager::Get().GetPlatformFile().FileExists(*FilePath))
		{
			UE_LOGF(LogModelContextProtocol, Error, "Codex configuration already exists at: %ls. TOML format does not support safe upsert - edit manually to add [mcp_servers.%ls].", *FilePath, ServerEntryName);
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
		for (const FServerConfiguration& ServerConfiguration : ServerConfigurations)
		{
			if (!ServerConfiguration.Command.IsEmpty() || !ServerConfiguration.Url.IsEmpty())
			{
				TomlContent += FString::Printf(TEXT("[mcp_servers.%s]\n"), *QuoteTomlString(ServerConfiguration.Name));
				TomlContent += FString::Printf(TEXT("%s = %s\n"), ServerConfiguration.Url.IsEmpty() ? TEXT("command") : TEXT("url"), *QuoteTomlString(ServerConfiguration.Url.IsEmpty() ? ServerConfiguration.Command : ServerConfiguration.Url));
				if (ServerConfiguration.Name == ServerEntryName && ServerConfiguration.Url.IsEmpty() && !UE59BridgeArgs.IsEmpty()) // UE59 (MCP-14)
				{
					TArray<FString> Quoted;
					for (const FString& Arg : UE59BridgeArgs)
					{
						Quoted.Add(QuoteTomlString(Arg));
					}
					TomlContent += FString::Printf(TEXT("args = [%s]\n"), *FString::Join(Quoted, TEXT(", ")));
				}
				TomlContent += TEXT("\n");
			}
		}

		if (FFileHelper::SaveStringToFile(TomlContent, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		{
			UE_LOGF(LogModelContextProtocol, Display, "MCP client configuration written to: %ls", *FilePath);
			return true;
		}

		UE_LOGF(LogModelContextProtocol, Warning, "Failed to write MCP client configuration to: %ls", *FilePath);
		return false;
	}

	bool WriteClientConfiguration(EModelContextProtocolClient Client, const FString& BaseDirectory, const TArray<FServerConfiguration>& ServerConfigurations)
	{
		const FClientConfigDescriptor Descriptor = GetClientConfigDescriptor(Client);
		if (Descriptor.RelativeFilePath.IsEmpty())
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Unknown MCP client type");
			return false;
		}

		const FString FilePath = ClientConfiguration::GetFilePath(Client, BaseDirectory);

		if (Descriptor.bIsToml)
		{
			return WriteTomlClientConfiguration(FilePath, ServerConfigurations);
		}
		else
		{
			return WriteJsonClientConfiguration(FilePath, Descriptor, ServerConfigurations);
		}
	}
}

namespace UE::ModelContextProtocol::ClientConfiguration
{
	FString GetRootDirectory(const FString& BaseDirectory)
	{
		// UE59 (MCP-11): -ModelContextProtocolConfigRoot=<dir> puts generated client files there (for example the project
		// folder when the engine source tree lives elsewhere).
		FString ConfigRoot;
		if (BaseDirectory.IsEmpty() && FParse::Value(FCommandLine::Get(), TEXT("ModelContextProtocolConfigRoot="), ConfigRoot) && !ConfigRoot.IsEmpty())
		{
			return FPaths::ConvertRelativePathToFull(ConfigRoot) / TEXT("");
		}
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

	bool RegisterServerConfiguration(const FServerConfiguration& ServerConfiguration)
	{
		check(IsInGameThread());
		if (ServerConfiguration.Name.IsEmpty() || ServerConfiguration.Name == Private::ServerEntryName || Private::RegisteredServerConfigurations.ContainsByPredicate([&ServerConfiguration](const FServerConfiguration& RegisteredServerConfiguration) { return RegisteredServerConfiguration.Name == ServerConfiguration.Name; }))
		{
			UE_LOGF(LogModelContextProtocol, Warning, "Invalid or duplicate MCP server name: '%ls'", *ServerConfiguration.Name);
			return false;
		}
		if (!ServerConfiguration.Command.IsEmpty() && !ServerConfiguration.Url.IsEmpty())
		{
			UE_LOGF(LogModelContextProtocol, Warning, "MCP server has both Command and Url: '%ls'", *ServerConfiguration.Name);
			return false;
		}
		Private::RegisteredServerConfigurations.Add(ServerConfiguration);
		return true;
	}

	bool UnregisterServerConfiguration(const FString& Name)
	{
		check(IsInGameThread());
		return Private::RegisteredServerConfigurations.RemoveAll([&Name](const FServerConfiguration& ServerConfiguration) { return ServerConfiguration.Name == Name; }) > 0;
	}

	bool Write(EModelContextProtocolClient Client, uint32 Port, const FString& UrlPath, const FString& BaseDirectory)
	{
		return Private::WriteClientConfiguration(Client, BaseDirectory, Private::BuildServerConfigurations(Port, UrlPath));
	}

	int32 WriteAll(uint32 Port, const FString& UrlPath, const FString& BaseDirectory)
	{
		const TArray<FServerConfiguration> ServerConfigurations = Private::BuildServerConfigurations(Port, UrlPath);
		int32 SuccessCount = 0;

		for (uint8 Index = 0; Index < static_cast<uint8>(EModelContextProtocolClient::Count); ++Index)
		{
			if (Private::WriteClientConfiguration(static_cast<EModelContextProtocolClient>(Index), BaseDirectory, ServerConfigurations))
			{
				++SuccessCount;
			}
		}

		return SuccessCount;
	}
}
