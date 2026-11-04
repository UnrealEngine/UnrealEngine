// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 additions to the MCP server (not in UE6).

#include "ModelContextProtocolUE59.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HttpServerModule.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "IModelContextProtocolTool.h"
#include "IPAddress.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolSettings.h"
#include "ModelContextProtocolToolSearch.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "ToolsetRegistry/ToolAccessMode.h"
#include "ToolsetRegistry/Toolset.h"
#include "ToolsetRegistry/ToolsetRegistry.h"
#if __has_include("Misc/AgentInstanceFile.h")
#include "Misc/AgentInstanceFile.h" // AIX-17 (aix lane): Core keeps <pid>.json for agent-mode processes
#define UE59_MCP_HAS_AGENT_INSTANCE 1
#else
#define UE59_MCP_HAS_AGENT_INSTANCE 0
#endif

// POSIX random source and file modes: Unix, Apple, Android and the web (emscripten's /dev/urandom); the Microsoft platforms use BCrypt
#if PLATFORM_UNIX || PLATFORM_APPLE || PLATFORM_ANDROID
#define UE59_MCP_POSIX_FILES 1
#elif defined(PLATFORM_WASM) && PLATFORM_WASM
#define UE59_MCP_POSIX_FILES 1
#else
#define UE59_MCP_POSIX_FILES 0
#endif

#if PLATFORM_MICROSOFT
#include "Microsoft/AllowMicrosoftPlatformTypes.h"
#include <bcrypt.h>
#include "Microsoft/HideMicrosoftPlatformTypes.h"
#elif UE59_MCP_POSIX_FILES
#include <stdio.h>
#include <sys/stat.h>
#endif

namespace UE::ModelContextProtocol::UE59
{
	namespace Private
	{
		FString RecordedProjectRecordPath;
		bool bWroteMachineRecord = false;
		bool bCoreOwnsMachineRecord = false;

		// Decided when the server starts (WriteInstanceRecord), so every request sees the decision that was logged.
		TOptional<bool> TokenRequiredDecision;
		uint32 TokenRequiredPort = 0;
		FString RecordedUrlPath;

		FCriticalSection AutoPortLock;
		TOptional<uint32> AutoPortCache;

		/** Bind addresses this process pinned for its MCP ports (the HTTP server uses these over the ini). */
		TMap<uint32, FString> PinnedBindAddresses;

		FString ReadBindAddress(uint32 Port)
		{
			if (const FString* Pinned = PinnedBindAddresses.Find(Port))
			{
				return *Pinned;
			}
			static const TCHAR* Section = TEXT("HTTPServer.Listeners");
			FString BindAddress = TEXT("localhost");
			GConfig->GetString(Section, TEXT("DefaultBindAddress"), BindAddress, GEngineIni);
			TArray<FString> Overrides;
			GConfig->GetArray(Section, TEXT("ListenerOverrides"), Overrides, GEngineIni);
			for (FString Override : Overrides)
			{
				Override.TrimStartAndEndInline();
				Override.ReplaceInline(TEXT("("), TEXT(""));
				Override.ReplaceInline(TEXT(")"), TEXT(""));
				uint32 OverridePort = 0;
				if (FParse::Value(*Override, TEXT("Port="), OverridePort) && OverridePort == Port)
				{
					// FHttpServerConfig uses the first override that names the port: do the same.
					FParse::Value(*Override, TEXT("BindAddress="), BindAddress);
					break;
				}
			}
			return BindAddress;
		}

		bool IsLoopbackBindAddress(const FString& BindAddress)
		{
			return BindAddress.Equals(TEXT("localhost"), ESearchCase::IgnoreCase) || BindAddress.StartsWith(TEXT("127."))
				|| BindAddress == TEXT("::1") || BindAddress == TEXT("[::1]");
		}

		/** Whether Port can be bound on the address the HTTP listener will use for it. */
		bool IsPortFree(uint32 Port)
		{
			ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
			if (!SocketSubsystem)
			{
				return true;
			}
			const FString BindAddress = ReadBindAddress(Port);
			// UE59 (mcp-7): probe the listener's own address and also the wildcard and loopback addresses. Windows lets
			// 127.0.0.1:P bind while another process holds 0.0.0.0:P (the release audit found two editors sharing a port that
			// way), so a port counts as free only when nothing holds it on any of them.
			for (int32 Kind = 0; Kind < 3; ++Kind)
			{
				TSharedRef<FInternetAddr> Address = SocketSubsystem->CreateInternetAddr();
				if (Kind == 1 || (Kind == 0 && BindAddress.Equals(TEXT("any"), ESearchCase::IgnoreCase)))
				{
					Address->SetAnyAddress();
				}
				else if (Kind == 2 || BindAddress.Equals(TEXT("localhost"), ESearchCase::IgnoreCase))
				{
					Address->SetLoopbackAddress();
				}
				else
				{
					bool bValid = false;
					Address->SetIp(*BindAddress, bValid);
					if (!bValid)
					{
						Address->SetLoopbackAddress();
					}
				}
				Address->SetPort(static_cast<int32>(Port));
				FSocket* Socket = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("UE59McpPortProbe"), Address->GetProtocolType());
				if (!Socket)
				{
					continue;
				}
				const bool bBound = Socket->Bind(*Address);
				Socket->Close();
				SocketSubsystem->DestroySocket(Socket);
				if (!bBound)
				{
					return false;
				}
			}
			return true;
		}

		FString GetProjectKey()
		{
			FString Key = FPaths::IsProjectFilePathSet() ? FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()) : FPaths::ConvertRelativePathToFull(FPaths::EngineDir());
			FPaths::NormalizeFilename(Key);
			Key.ToLowerInline();
			return Key;
		}

		constexpr uint32 AutoPortRangeStart = 8200;
		constexpr uint32 AutoPortRangeSize = 300;

		TOptional<uint32> FindFreeAutoPort(uint32 StartOffset, TOptional<uint32> Skip)
		{
			for (uint32 Step = 0; Step < AutoPortRangeSize; ++Step)
			{
				const uint32 Port = AutoPortRangeStart + (StartOffset + Step) % AutoPortRangeSize;
				if ((!Skip.IsSet() || Port != Skip.GetValue()) && IsPortFree(Port))
				{
					return Port;
				}
			}
			return {};
		}

		FString GetSavedDir()
		{
			return FPaths::IsProjectFilePathSet() ? FPaths::ProjectSavedDir() : FPaths::EngineSavedDir();
		}

		FString GetUserDataDirectory()
		{
			FString Base = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA"));
			if (Base.IsEmpty())
			{
				Base = FPlatformProcess::UserSettingsDir();
			}
			return FPaths::Combine(Base, TEXT("UnrealEngine"));
		}

		bool WriteJson(const FString& Path, const TSharedRef<FJsonObject>& Object)
		{
			FString Text;
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
			if (!FJsonSerializer::Serialize(Object, Writer))
			{
				return false;
			}
			return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		}

		bool FillSecureRandom(TArray<uint8>& OutBytes, int32 NumBytes)
		{
			OutBytes.SetNumZeroed(NumBytes);
#if PLATFORM_MICROSOFT
			return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, OutBytes.GetData(), static_cast<ULONG>(NumBytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
#elif UE59_MCP_POSIX_FILES
			FILE* Random = fopen("/dev/urandom", "rb");
			if (!Random)
			{
				return false;
			}
			const size_t Read = fread(OutBytes.GetData(), 1, static_cast<size_t>(NumBytes), Random);
			fclose(Random);
			return Read == static_cast<size_t>(NumBytes);
#else
			// Remaining platforms: their secure random APIs live in their platform extensions; until one is wired here
			// the server runs without an auth token file on them (disabled-inventory/int.md)
			return false;
#endif
		}

		void RestrictToUser(const FString& Path)
		{
#if UE59_MCP_POSIX_FILES
			// Owner read and write only. On Windows the file lives under %LOCALAPPDATA%, whose ACL is the user's.
			chmod(TCHAR_TO_UTF8(*Path), S_IRUSR | S_IWUSR);
#endif
		}

		bool ConstantTimeEquals(const FString& A, const FString& B)
		{
			const int32 Len = FMath::Max(A.Len(), B.Len());
			uint32 Diff = static_cast<uint32>(A.Len() ^ B.Len());
			for (int32 Index = 0; Index < Len; ++Index)
			{
				const TCHAR CA = Index < A.Len() ? A[Index] : 0;
				const TCHAR CB = Index < B.Len() ? B[Index] : 0;
				Diff |= static_cast<uint32>(CA ^ CB);
			}
			return Diff == 0;
		}

		int32 CountAdditionalAllowedOrigins()
		{
			int32 ValidOrigins = 0;
			for (const FString& Origin : GetAdditionalAllowedOrigins())
			{
				ValidOrigins += Origin.TrimStartAndEnd().IsEmpty() ? 0 : 1;
			}
			return ValidOrigins;
		}

		bool ComputeTokenRequired(uint32 Port)
		{
			return DecideTokenRequired(GetTokenMode(), ReadBindAddress(Port), CountAdditionalAllowedOrigins());
		}
	}

	bool DecideTokenRequired(ETokenMode Mode, const FString& BindAddress, int32 NumAdditionalAllowedOrigins)
	{
		switch (Mode)
		{
		case ETokenMode::Off:
			return false;
		case ETokenMode::Required:
			return true;
		default:
			break;
		}
		// Auto. No token on loopback, as in UE6, whether the editor started the server by default (bAutoStartServer) or it
		// was asked for. Listening beyond loopback, or admitting extra origins, lets callers on other machines reach the
		// tools, so those need the token.
		return NumAdditionalAllowedOrigins > 0 || !Private::IsLoopbackBindAddress(BindAddress.TrimStartAndEnd());
	}

	void PinListenerBindAddress(uint32 Port)
	{
		check(IsInGameThread());
		Private::PinnedBindAddresses.Remove(Port);
		const FString IniAddress = Private::ReadBindAddress(Port);
		bool bAllowNonLoopback = FParse::Param(FCommandLine::Get(), TEXT("ModelContextProtocolAllowRemote"));
		if (!bAllowNonLoopback)
		{
			GConfig->GetBool(TEXT("ModelContextProtocol.UE59"), TEXT("bAllowNonLoopback"), bAllowNonLoopback, GEngineIni);
		}
		FString Address = IniAddress;
		if (!Private::IsLoopbackBindAddress(IniAddress))
		{
			if (bAllowNonLoopback)
			{
				UE_LOGF(LogModelContextProtocol, Warning, "MCP server on port %u listens on '%ls' (non-loopback allowed by -ModelContextProtocolAllowRemote or bAllowNonLoopback); requests need the bearer token unless TokenMode=Off.", Port, *IniAddress);
			}
			else
			{
				UE_LOGF(LogModelContextProtocol, Log, "MCP server on port %u listens on loopback only (the ini's bind address '%ls' applies to other HTTP servers; -ModelContextProtocolAllowRemote opts out).", Port, *IniAddress);
				Address = TEXT("127.0.0.1");
			}
		}
		// Pinning also turns off SO_REUSEADDR for the port, so a second process cannot share an MCP port.
		FHttpServerModule::Get().SetListenerBindAddress(Port, Address);
		Private::PinnedBindAddresses.Add(Port, Address);
	}

	bool IsTokenRequiredForClients(uint32 Port)
	{
		// Only this process's running server on Port decides; any other port (another process, a test) keeps UE6's URL entry.
		return Private::TokenRequiredDecision.IsSet() && Private::TokenRequiredPort == Port && Private::TokenRequiredDecision.GetValue();
	}

	FString MakeSecureRandomHex(int32 NumBytes)
	{
		TArray<uint8> Bytes;
		if (!Private::FillSecureRandom(Bytes, NumBytes))
		{
			return FString();
		}
		return BytesToHex(Bytes.GetData(), Bytes.Num()).ToLower();
	}

	bool IsAutoPortMode()
	{
		FString Value;
		return FParse::Value(FCommandLine::Get(), TEXT("ModelContextProtocolPort="), Value) && Value.Equals(TEXT("auto"), ESearchCase::IgnoreCase);
	}

	TOptional<uint32> GetAutoPort()
	{
		if (!IsAutoPortMode())
		{
			return {};
		}
		FScopeLock Lock(&Private::AutoPortLock);
		if (!Private::AutoPortCache.IsSet())
		{
			const FString Key = Private::GetProjectKey();
			const uint32 Base = FCrc::StrCrc32(*Key) % Private::AutoPortRangeSize;
			Private::AutoPortCache = Private::FindFreeAutoPort(Base, {});
			if (Private::AutoPortCache.IsSet())
			{
				UE_LOGF(LogModelContextProtocol, Log, "-ModelContextProtocolPort=auto picked port %u (base %u from '%ls').", Private::AutoPortCache.GetValue(), Private::AutoPortRangeStart + Base, *Key);
			}
			else
			{
				UE_LOGF(LogModelContextProtocol, Warning, "-ModelContextProtocolPort=auto found no free port in %u-%u; using the settings port.", Private::AutoPortRangeStart, Private::AutoPortRangeStart + Private::AutoPortRangeSize - 1);
			}
		}
		return Private::AutoPortCache;
	}

	TOptional<uint32> NextAutoPort(uint32 FailedPort)
	{
		if (!IsAutoPortMode() || FailedPort < Private::AutoPortRangeStart)
		{
			return {};
		}
		FScopeLock Lock(&Private::AutoPortLock);
		// Another process took the port between the probe and the bind: move on from the one that failed.
		Private::AutoPortCache = Private::FindFreeAutoPort(FailedPort - Private::AutoPortRangeStart + 1, FailedPort);
		return Private::AutoPortCache;
	}

	FString GetInstancesDirectory()
	{
		return FPaths::Combine(Private::GetUserDataDirectory(), TEXT("Instances"));
	}

	void WriteInstanceRecord(uint32 Port, const FString& UrlPath)
	{
		// Another server of this process already owns the record and the token decision (this one is, for example, an
		// automation test's): leave both to it, so stopping this one does not remove or change them.
		if (Private::TokenRequiredDecision.IsSet() && Private::TokenRequiredPort != Port)
		{
			return;
		}

		// Fix the token decision for this run of the server.
		Private::TokenRequiredDecision = Private::ComputeTokenRequired(Port);
		Private::TokenRequiredPort = Port;
		Private::RecordedUrlPath = UrlPath;
		if (!Private::TokenRequiredDecision.GetValue() && GetTokenMode() == ETokenMode::Auto)
		{
			static bool bLoggedLoopbackRisk = false;
			if (!bLoggedLoopbackRisk)
			{
				bLoggedLoopbackRisk = true;
				UE_LOGF(LogModelContextProtocol, Display, "MCP server on port %u needs no token (TokenMode=auto on loopback): any local process, and any browser page served from localhost, 127.0.0.1 or [::1], can call the editor's tools. To require the token, set [ModelContextProtocol.UE59] TokenMode=required in Engine ini or pass -ModelContextProtocolToken=required.", Port);
			}
		}

		const TSharedRef<FJsonObject> Record = MakeShared<FJsonObject>();
		Record->SetNumberField(TEXT("pid"), FPlatformProcess::GetCurrentProcessId());
		Record->SetStringField(TEXT("project"), FPaths::IsProjectFilePathSet() ? FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()) : FString());
		Record->SetStringField(TEXT("projectName"), FApp::GetProjectName());
		Record->SetStringField(TEXT("engineDir"), FPaths::ConvertRelativePathToFull(FPaths::EngineDir()));
		Record->SetStringField(TEXT("engineVersion"), FEngineVersion::Current().ToString());
		Record->SetStringField(TEXT("kind"), IsRunningCommandlet() ? TEXT("commandlet") : (GIsEditor ? TEXT("editor") : TEXT("game")));
		const TSharedRef<FJsonObject> Ports = MakeShared<FJsonObject>();
		Ports->SetNumberField(TEXT("mcp"), Port);
		Record->SetObjectField(TEXT("ports"), Ports);
		const FString BindAddress = Private::ReadBindAddress(Port);
		const FString Host = (Private::IsLoopbackBindAddress(BindAddress) || BindAddress.Equals(TEXT("any"), ESearchCase::IgnoreCase))
			? FString(TEXT("127.0.0.1")) : (BindAddress.Contains(TEXT(":")) && !BindAddress.StartsWith(TEXT("[")) ? TEXT("[") + BindAddress + TEXT("]") : BindAddress);
		const FString Url = FString::Printf(TEXT("http://%s:%u%s"), *Host, Port, *UrlPath);
		Record->SetStringField(TEXT("mcpUrl"), Url);
		Record->SetBoolField(TEXT("tokenRequired"), Private::TokenRequiredDecision.GetValue());
		if (Private::TokenRequiredDecision.GetValue())
		{
			Record->SetStringField(TEXT("tokenFile"), GetTokenFilePath());
		}
		Record->SetBoolField(TEXT("readOnly"), IsReadOnlyMode());
		Record->SetBoolField(TEXT("agentMode"), FParse::Param(FCommandLine::Get(), TEXT("AgentMode")) || !FPlatformMisc::GetEnvironmentVariable(TEXT("UE_AGENT_MODE")).IsEmpty());
		Record->SetStringField(TEXT("startTimeUtc"), FDateTime::UtcNow().ToIso8601());

		const FString MachinePath = FPaths::Combine(GetInstancesDirectory(), FString::Printf(TEXT("%u.json"), FPlatformProcess::GetCurrentProcessId()));
		const FString ProjectPath = FPaths::Combine(Private::GetSavedDir(), TEXT("ModelContextProtocol"), TEXT("instance.json"));
		TArray<FString> Paths = { MachinePath, ProjectPath };
		Private::bCoreOwnsMachineRecord = false;
#if UE59_MCP_HAS_AGENT_INSTANCE
		// In agent mode Core owns <pid>.json (AIX-17): add the MCP port and URL to it instead of rewriting it.
		if (UE::AgentInstance::IsEnabled())
		{
			UE::AgentInstance::SetPort(TEXT("mcp"), Port);
			UE::AgentInstance::SetField(TEXT("mcp_url"), Url);
			Paths = { ProjectPath };
			Private::bCoreOwnsMachineRecord = true;
		}
#endif
		for (const FString& Path : Paths)
		{
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), /*Tree*/ true);
			if (!Private::WriteJson(Path, Record))
			{
				UE_LOGF(LogModelContextProtocol, Warning, "Could not write the MCP instance record '%ls'.", *Path);
			}
		}
		Private::bWroteMachineRecord = !Private::bCoreOwnsMachineRecord;
		Private::RecordedProjectRecordPath = ProjectPath;
	}

	void RemoveInstanceRecord(uint32 Port)
	{
		if (!Private::TokenRequiredDecision.IsSet() || Private::TokenRequiredPort != Port)
		{
			return; // Not the server that wrote the record (see WriteInstanceRecord).
		}
		Private::TokenRequiredDecision.Reset();
		if (Private::bCoreOwnsMachineRecord)
		{
#if UE59_MCP_HAS_AGENT_INSTANCE
			// The file stays Core's; the server is gone.
			UE::AgentInstance::SetPort(TEXT("mcp"), 0);
			UE::AgentInstance::SetField(TEXT("mcp_url"), FString());
#endif
			Private::bCoreOwnsMachineRecord = false;
		}
		else if (Private::bWroteMachineRecord)
		{
			const FString MachinePath = FPaths::Combine(GetInstancesDirectory(), FString::Printf(TEXT("%u.json"), FPlatformProcess::GetCurrentProcessId()));
			IFileManager::Get().Delete(*MachinePath, /*RequireExists*/ false, /*EvenReadOnly*/ true, /*Quiet*/ true);
		}
		Private::bWroteMachineRecord = false;
		if (!Private::RecordedProjectRecordPath.IsEmpty())
		{
			// Another editor of the same project may have written the record since: delete it only while it names this process.
			FString Text;
			TSharedPtr<FJsonObject> Existing;
			double RecordPid = 0.0;
			const bool bOurs = !FFileHelper::LoadFileToString(Text, *Private::RecordedProjectRecordPath)
				|| !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Existing) || !Existing.IsValid()
				|| !Existing->TryGetNumberField(TEXT("pid"), RecordPid) || static_cast<uint32>(RecordPid) == FPlatformProcess::GetCurrentProcessId();
			if (bOurs)
			{
				IFileManager::Get().Delete(*Private::RecordedProjectRecordPath, false, true, true);
			}
			Private::RecordedProjectRecordPath.Reset();
		}
	}

	ETokenMode GetTokenMode()
	{
		FString Value;
		if (!FParse::Value(FCommandLine::Get(), TEXT("ModelContextProtocolToken="), Value))
		{
			GConfig->GetString(TEXT("ModelContextProtocol.UE59"), TEXT("TokenMode"), Value, GEngineIni);
		}
		return ParseTokenMode(Value);
	}

	ETokenMode ParseTokenMode(const FString& InValue)
	{
		const FString Value = InValue.TrimStartAndEnd();
		if (Value.IsEmpty() || Value.Equals(TEXT("auto"), ESearchCase::IgnoreCase))
		{
			return ETokenMode::Auto;
		}
		if (Value.Equals(TEXT("off"), ESearchCase::IgnoreCase))
		{
			return ETokenMode::Off;
		}
		if (!Value.Equals(TEXT("required"), ESearchCase::IgnoreCase))
		{
			static bool bLogged = false;
			if (!bLogged)
			{
				bLogged = true;
				// The value is not echoed: a mistyped switch can hold a secret.
				UE_LOGF(LogModelContextProtocol, Error, "Unknown MCP token mode (expected off, auto or required); requiring the bearer token.");
			}
		}
		return ETokenMode::Required;
	}

	bool IsTokenRequired(uint32 Port)
	{
		if (Private::TokenRequiredDecision.IsSet() && Private::TokenRequiredPort == Port)
		{
			return Private::TokenRequiredDecision.GetValue();
		}
		return Private::ComputeTokenRequired(Port);
	}

	void OnAdditionalAllowedOriginsEdited()
	{
		// The running server decided "no token" at start (Auto on loopback). Extra origins added in the settings since then
		// admit callers from other machines: from now on that server requires the token, and its instance record says so.
		if (!Private::TokenRequiredDecision.IsSet() || Private::TokenRequiredDecision.GetValue() || GetTokenMode() != ETokenMode::Auto
			|| Private::CountAdditionalAllowedOrigins() == 0)
		{
			return;
		}
		const uint32 Port = Private::TokenRequiredPort;
		WriteInstanceRecord(Port, Private::RecordedUrlPath);
		Private::TokenRequiredDecision = true;
		GetOrCreateToken();
		UE_LOGF(LogModelContextProtocol, Warning, "AdditionalAllowedOrigins now has entries: the MCP server on port %u requires the bearer token from now on; the token is in '%ls'.", Port, *GetTokenFilePath());
	}

	bool IsCurrentServerTokenRequired()
	{
		return Private::TokenRequiredDecision.Get(false);
	}

	FString GetTokenFilePath()
	{
		const FString Key = Private::GetProjectKey();
		const FString FileName = FString::Printf(TEXT("%s-%08x.token"), *FPaths::GetBaseFilename(Key), FCrc::StrCrc32(*Key));
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(Private::GetUserDataDirectory(), TEXT("ModelContextProtocol"), TEXT("tokens"), FileName));
	}

	FString GetOrCreateToken()
	{
		static FCriticalSection TokenLock;
		static FString CachedToken;
		FScopeLock Lock(&TokenLock);
		if (!CachedToken.IsEmpty())
		{
			return CachedToken;
		}
		const FString Path = GetTokenFilePath();
		auto ReadToken = [&Path]()
		{
			FString Text;
			if (FFileHelper::LoadFileToString(Text, *Path))
			{
				Text.TrimStartAndEndInline();
			}
			return Text.Len() >= 64 ? Text : FString();
		};
		FString Token = ReadToken();
		if (Token.IsEmpty())
		{
			const FString NewToken = MakeSecureRandomHex(32);
			if (NewToken.IsEmpty())
			{
				UE_LOGF(LogModelContextProtocol, Error, "The platform's secure random source failed; MCP requests that need the token are refused.");
				return FString();
			}
			// Create the file exclusively: write a temporary file, then move it in without replacing. When another editor
			// of the project won the race, its token is the one in the file, and that is the one to use.
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
			const FString Temporary = Path + TEXT(".") + MakeSecureRandomHex(8) + TEXT(".tmp");
			if (FFileHelper::SaveStringToFile(NewToken, *Temporary, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				Private::RestrictToUser(Temporary);
				if (!IFileManager::Get().Move(*Path, *Temporary, /*bReplace*/ false, /*bEvenIfReadOnly*/ false, /*bAttributes*/ false, /*bDoNotRetryOrError*/ true))
				{
					IFileManager::Get().Delete(*Temporary, false, true, true);
				}
			}
			Token = ReadToken();
			if (Token.IsEmpty())
			{
				UE_LOGF(LogModelContextProtocol, Error, "Could not create the MCP token file; MCP requests that need the token are refused.");
				return FString();
			}
		}
		CachedToken = Token;
		return CachedToken;
	}

	bool AuthorizeRequest(uint32 Port, const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
	{
		if (!IsTokenRequired(Port))
		{
			return true;
		}
		const FString Token = GetOrCreateToken();
		if (!Token.IsEmpty())
		{
			for (const TPair<FString, TArray<FString>>& Header : Request.Headers)
			{
				if (!Header.Key.Equals(TEXT("Authorization"), ESearchCase::IgnoreCase))
				{
					continue;
				}
				for (const FString& Value : Header.Value)
				{
					FString Scheme, Credentials;
					if (Value.TrimStartAndEnd().Split(TEXT(" "), &Scheme, &Credentials) && Scheme.Equals(TEXT("Bearer"), ESearchCase::IgnoreCase)
						&& Private::ConstantTimeEquals(Credentials.TrimStartAndEnd(), Token))
					{
						return true;
					}
				}
			}
		}
		const TSharedRef<FJsonObject> Error = MakeShared<FJsonObject>();
		Error->SetNumberField(TEXT("code"), -32001);
		Error->SetStringField(TEXT("message"), TEXT("Unauthorized: this server needs 'Authorization: Bearer <token>'. The instance record names the token file."));
		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetStringField(TEXT("jsonrpc"), TEXT("2.0"));
		Body->SetField(TEXT("id"), MakeShared<FJsonValueNull>());
		Body->SetObjectField(TEXT("error"), Error);
		FString Text;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
		FJsonSerializer::Serialize(Body, Writer);
		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(Text, TEXT("application/json"));
		Response->Code = EHttpServerResponseCodes::Denied;
		Response->Headers.Add(TEXT("WWW-Authenticate"), { TEXT("Bearer") });
		OnComplete(MoveTemp(Response));
		return false;
	}

	bool IsReadOnlyMode()
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("ModelContextProtocolReadOnly")))
		{
			return true;
		}
#if !WITH_EDITOR && !IS_PROGRAM
		// Cooked games (Development/Test; Shipping has no MCP): default-deny for tools that change or execute anything.
		// Read tools (console variables, logs, perf, captures, navigation queries) run; input and console commands need
		// -ModelContextProtocolAllowWrite.
		return !FParse::Param(FCommandLine::Get(), TEXT("ModelContextProtocolAllowWrite"));
#else
		return false;
#endif
	}

	void RemoveNonReadOnlyTools(TArray<TSharedPtr<FJsonValue>>& Tools)
	{
		if (!IsReadOnlyMode())
		{
			return;
		}
		Tools.RemoveAll([](const TSharedPtr<FJsonValue>& Tool)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			const TSharedPtr<FJsonObject>* ToolAnnotations = nullptr;
			FString AccessMode;
			const bool bRead = Tool.IsValid() && Tool->TryGetObject(Object) && Object && (*Object)->TryGetObjectField(TEXT("annotations"), ToolAnnotations)
				&& (*ToolAnnotations)->TryGetStringField(TEXT("accessMode"), AccessMode)
				&& UE::ToolsetRegistry::ParseAccessMode(AccessMode).Get(EToolAccessMode::Execute) == EToolAccessMode::Read;
			return !bRead;
		});
	}

	TOptional<FString> GetReadOnlyRefusal(const FString& ToolName, const TSharedPtr<FJsonObject>& Annotations)
	{
		if (!IsReadOnlyMode())
		{
			return {};
		}
		bool bReadOnly = false;
		if (Annotations.IsValid() && Annotations->TryGetBoolField(TEXT("readOnlyHint"), bReadOnly) && bReadOnly)
		{
			return {};
		}
		// Tools resolved through call_tool carry no annotations: read the access mode from the toolset's schema.
		if (!Annotations.IsValid())
		{
			FString ToolsetName, ShortName;
			UE::ToolsetRegistry::FToolsetRegistry* Registry = UE::ToolsetRegistry::FToolsetRegistry::Get();
			const TSharedPtr<UE::ToolsetRegistry::FToolset> Toolset = (Registry && ToolName.Split(TEXT("."), &ToolsetName, &ShortName, ESearchCase::CaseSensitive, ESearchDir::FromEnd)) ? Registry->Find(ToolsetName) : nullptr;
			const TSharedPtr<FJsonObject> Schema = Toolset.IsValid() ? Toolset->GetJsonSchema().GetJsonObject() : nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
			if (Schema.IsValid() && Schema->TryGetArrayField(TEXT("tools"), Tools))
			{
				for (const TSharedPtr<FJsonValue>& Tool : *Tools)
				{
					const TOptional<FString> Name = UE::ToolsetRegistry::FToolsetJsonSchema::TryGetToolName(Tool);
					const TSharedPtr<FJsonObject>* ToolAnnotations = nullptr;
					FString AccessMode;
					if (Name.IsSet() && (Name.GetValue() == ShortName || Name.GetValue() == ToolName)
						&& Tool->AsObject()->TryGetObjectField(TEXT("annotations"), ToolAnnotations)
						&& (*ToolAnnotations)->TryGetStringField(TEXT("accessMode"), AccessMode)
						&& UE::ToolsetRegistry::ParseAccessMode(AccessMode).Get(EToolAccessMode::Execute) == EToolAccessMode::Read)
					{
						return {};
					}
				}
			}
		}
		// Name the cause: the switch, or the cooked-game default.
		const TCHAR* Cause = FParse::Param(FCommandLine::Get(), TEXT("ModelContextProtocolReadOnly"))
			? TEXT("-ModelContextProtocolReadOnly")
			: TEXT("the default for cooked games; start the game with -ModelContextProtocolAllowWrite to allow it");
		return FString::Printf(TEXT("'%s' is not a read-only tool, and this server runs in read-only mode (%s)."), *ToolName, Cause);
	}

	TOptional<FString> GetReadOnlyRefusal(const IModelContextProtocolTool& Tool)
	{
		if (!IsReadOnlyMode())
		{
			return {};
		}
		const FString Name = Tool.GetName();
		if (Name.Equals(UE::ModelContextProtocol::CallToolName, ESearchCase::IgnoreCase))
		{
			return {}; // call_tool checks the tool it forwards to
		}
		// start_job checks the tool it runs, and the other job tools only read or stop jobs that start_job let in
		// (A cooked game is read-only by default and could run no read tool as a job).
		for (const TCHAR* JobTool : { TEXT("start_job"), TEXT("cancel_job") })
		{
			if (Name.Equals(JobTool, ESearchCase::IgnoreCase))
			{
				return {};
			}
		}
		return GetReadOnlyRefusal(Name, Tool.GetAnnotations());
	}
}
