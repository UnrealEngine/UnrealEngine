// Copyright Epic Games, Inc. All Rights Reserved.

#include "ArtifactMockServer.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "ArtifactDownloadManagerLog.h"

namespace UE::ArtifactDownloadManager::MockServerPrivate
{
constexpr double StartTimeoutSeconds = 30.0;
constexpr double ConfigTimeoutSeconds = 10.0;
constexpr double StopTimeoutSeconds = 5.0;
constexpr int32 IdleTimeoutSeconds = 900;
constexpr int32 FileRetries = 50;

/** Engine Python for this platform. Empty if there is none. */
FString GetPythonPath()
{
	const FString PythonRoot = FPaths::Combine(FPaths::EngineDir(), TEXT("Binaries"), TEXT("ThirdParty"), TEXT("Python3"));
#if PLATFORM_WINDOWS
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(PythonRoot, TEXT("Win64"), TEXT("python.exe")));
#elif PLATFORM_MAC
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(PythonRoot, TEXT("Mac"), TEXT("bin"), TEXT("python3")));
#elif PLATFORM_LINUX
	return FPaths::ConvertRelativePathToFull(FPaths::Combine(PythonRoot, TEXT("Linux"), TEXT("bin"), TEXT("python3")));
#else
	return FString();
#endif
}

/** The server script, inside the MetaHumanSDK plugin. Empty if the plugin is missing. */
FString GetScriptPath()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("MetaHumanSDK"));
	if (!Plugin.IsValid())
	{
		return FString();
	}
	return FPaths::ConvertRelativePathToFull(
	    FPaths::Combine(
	        Plugin->GetBaseDir(), TEXT("Source"), TEXT("ArtifactDownloadManager"), TEXT("Tests"), TEXT("MockServer"), TEXT("artifact_mock_server.py")
	    )
	);
}

/** Reads a file the server may be writing. Retries while it is locked. */
bool LoadSharedFile(const FString& Path, FString& OutText)
{
	for (int32 Attempt = 0; Attempt < FileRetries; ++Attempt)
	{
		if (!FPaths::FileExists(Path))
		{
			return false;
		}
		if (FFileHelper::LoadFileToString(OutText, *Path, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite | FILEREAD_Silent))
		{
			return true;
		}
		FPlatformProcess::Sleep(0.01f);
	}
	return false;
}

TSharedPtr<FJsonObject> ParseObject(const FString& Text)
{
	TSharedPtr<FJsonObject> Object;
	const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Object))
	{
		return nullptr;
	}
	return Object;
}

FString GetStringOrEmpty(const FJsonObject& Object, const FStringView Field)
{
	FString Value;
	if (Object.TryGetStringField(Field, Value))
	{
		return Value;
	}
	return FString();
}

bool ParseRequest(const FString& Line, FArtifactMockRequest& OutRequest)
{
	const TSharedPtr<FJsonObject> Object = ParseObject(Line);
	if (!Object.IsValid())
	{
		return false;
	}

	FArtifactMockRequest Request;
	// A line without seq or status is broken.
	if (!Object->TryGetNumberField(TEXT("seq"), Request.Sequence) || !Object->TryGetNumberField(TEXT("status"), Request.Status))
	{
		return false;
	}
	if (!Object->TryGetNumberField(TEXT("time"), Request.Time))
	{
		Request.Time = 0.0;
	}
	Request.Method = GetStringOrEmpty(*Object, TEXT("method"));
	Request.Path = GetStringOrEmpty(*Object, TEXT("path"));
	Request.Call = GetStringOrEmpty(*Object, TEXT("call"));
	Request.Id = GetStringOrEmpty(*Object, TEXT("id"));
	Request.Authorization = GetStringOrEmpty(*Object, TEXT("authorization"));
	Request.Range = GetStringOrEmpty(*Object, TEXT("range"));
	Request.Body = GetStringOrEmpty(*Object, TEXT("body"));
	Request.RequestId = GetStringOrEmpty(*Object, TEXT("requestId"));
	if (!Object->TryGetNumberField(TEXT("fault"), Request.FaultIndex))
	{
		Request.FaultIndex = INDEX_NONE;
	}
	if (!Object->TryGetBoolField(TEXT("dropped"), Request.bDropped))
	{
		Request.bDropped = false;
	}

	const TSharedPtr<FJsonObject>* Headers = nullptr;
	if (Object->TryGetObjectField(TEXT("headers"), Headers))
	{
		for (const TPair<FJsonObject::FStringType, TSharedPtr<FJsonValue>>& Header : (*Headers)->Values)
		{
			FString Value;
			if (Header.Value.IsValid() && Header.Value->TryGetString(Value))
			{
				Request.Headers.Emplace(FString(Header.Key), MoveTemp(Value));
			}
		}
	}

	const TArray<TSharedPtr<FJsonValue>>* Query = nullptr;
	if (Object->TryGetArrayField(TEXT("query"), Query))
	{
		for (const TSharedPtr<FJsonValue>& PairValue : *Query)
		{
			const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
			if (PairValue.IsValid() && PairValue->TryGetArray(Pair) && Pair->Num() == 2)
			{
				FString Key;
				FString Value;
				if ((*Pair)[0]->TryGetString(Key) && (*Pair)[1]->TryGetString(Value))
				{
					Request.Query.Emplace(MoveTemp(Key), MoveTemp(Value));
				}
			}
		}
	}

	OutRequest = MoveTemp(Request);
	return true;
}
} // namespace UE::ArtifactDownloadManager::MockServerPrivate

bool FArtifactMockRequest::HasHeader(const FStringView Name) const
{
	for (const TPair<FString, FString>& Header : Headers)
	{
		if (FStringView(Header.Key).Equals(Name, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

bool FArtifactMockRequest::HasQuery(const FStringView Name) const
{
	for (const TPair<FString, FString>& Pair : Query)
	{
		if (FStringView(Pair.Key).Equals(Name, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}

FString FArtifactMockRequest::GetQueryValue(const FStringView Name) const
{
	for (const TPair<FString, FString>& Pair : Query)
	{
		if (FStringView(Pair.Key).Equals(Name, ESearchCase::CaseSensitive))
		{
			return Pair.Value;
		}
	}
	return FString();
}

TArray<FString> FArtifactMockRequest::GetQueryValues(const FStringView Name) const
{
	TArray<FString> Values;
	for (const TPair<FString, FString>& Pair : Query)
	{
		if (FStringView(Pair.Key).Equals(Name, ESearchCase::CaseSensitive))
		{
			Values.Add(Pair.Value);
		}
	}
	return Values;
}

FArtifactMockServer::~FArtifactMockServer()
{
	Stop();
}

bool FArtifactMockServer::Start()
{
	using namespace UE::ArtifactDownloadManager::MockServerPrivate;

	if (IsRunning())
	{
		return true;
	}
	Stop();

	const FString PythonPath = GetPythonPath();
	if (PythonPath.IsEmpty() || !FPaths::FileExists(PythonPath))
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: no engine Python at '%ls'.", *PythonPath);
		return false;
	}
	const FString ScriptPath = GetScriptPath();
	if (ScriptPath.IsEmpty() || !FPaths::FileExists(ScriptPath))
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: script not found at '%ls'.", *ScriptPath);
		return false;
	}

	Folder = FPaths::ConvertRelativePathToFull(
	    FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("ArtifactMockServer"), FGuid::NewGuid().ToString(EGuidFormats::Digits))
	);
	if (!IFileManager::Get().MakeDirectory(*Folder, true))
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: could not create '%ls'.", *Folder);
		Folder.Reset();
		return false;
	}

	const FString Params = FString::Printf(
	    TEXT("-B -u \"%s\" --dir \"%s\" --parent-pid %u --idle-timeout %d"), *ScriptPath, *Folder, FPlatformProcess::GetCurrentProcessId(), IdleTimeoutSeconds
	);
	Process = FPlatformProcess::CreateProc(*PythonPath, *Params, false, true, true, nullptr, 0, *Folder, nullptr, nullptr);
	if (!Process.IsValid())
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: could not run '%ls %ls'.", *PythonPath, *Params);
		Stop();
		return false;
	}

	const FString ReadyPath = FPaths::Combine(Folder, TEXT("ready.json"));
	const double Deadline = FPlatformTime::Seconds() + StartTimeoutSeconds;
	while (FPlatformTime::Seconds() < Deadline)
	{
		FString ReadyText;
		if (LoadSharedFile(ReadyPath, ReadyText))
		{
			const TSharedPtr<FJsonObject> Ready = ParseObject(ReadyText);
			int32 ReadyPort = 0;
			if (Ready.IsValid() && Ready->TryGetNumberField(TEXT("port"), ReadyPort) && ReadyPort > 0)
			{
				Port = ReadyPort;
				return true;
			}
		}
		if (!FPlatformProcess::IsProcRunning(Process))
		{
			UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: exited before it was ready. Log:\n%ls", *ReadServerLog());
			Stop();
			return false;
		}
		FPlatformProcess::Sleep(0.05f);
	}

	UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: not ready after %.0f s. Log:\n%ls", StartTimeoutSeconds, *ReadServerLog());
	Stop();
	return false;
}

void FArtifactMockServer::Stop()
{
	using namespace UE::ArtifactDownloadManager::MockServerPrivate;

	if (Process.IsValid())
	{
		if (FPlatformProcess::IsProcRunning(Process))
		{
			FPlatformProcess::TerminateProc(Process, true);
			const double Deadline = FPlatformTime::Seconds() + StopTimeoutSeconds;
			while (FPlatformProcess::IsProcRunning(Process) && FPlatformTime::Seconds() < Deadline)
			{
				FPlatformProcess::Sleep(0.01f);
			}
		}
		FPlatformProcess::CloseProc(Process);
		Process = FProcHandle();
	}

	if (!Folder.IsEmpty())
	{
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		Folder.Reset();
	}
	Port = 0;
	ConfigSequence = 0;
	RequestLinesToSkip = 0;
}

bool FArtifactMockServer::IsRunning() const
{
	return Port > 0 && Process.IsValid() && FPlatformProcess::IsProcRunning(Process);
}

FString FArtifactMockServer::GetBaseUrl() const
{
	return Port > 0 ? FString::Printf(TEXT("http://127.0.0.1:%d"), Port) : FString();
}

FString FArtifactMockServer::GetServiceUrl() const
{
	return Port > 0 ? GetBaseUrl() + TEXT("/api/ue/content/") : FString();
}

bool FArtifactMockServer::SetConfig(const TSharedRef<FJsonObject>& Config)
{
	FString ConfigJson;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
	    TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&ConfigJson);
	if (!FJsonSerializer::Serialize(Config, Writer))
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: could not write the config as JSON.");
		return false;
	}
	return SetConfigJson(ConfigJson);
}

bool FArtifactMockServer::SetConfigJson(const FString& ConfigJson)
{
	using namespace UE::ArtifactDownloadManager::MockServerPrivate;

	if (!IsRunning())
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: SetConfig while not running.");
		return false;
	}
	if (!ParseObject(ConfigJson).IsValid())
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: the config is not a JSON object.");
		return false;
	}

	++ConfigSequence;
	const FString Wrapped = FString::Printf(TEXT("{\"sequence\":%d,\"config\":%s}"), ConfigSequence, *ConfigJson);
	const FString ConfigPath = FPaths::Combine(Folder, TEXT("config.json"));

	bool bSaved = false;
	for (int32 Attempt = 0; Attempt < FileRetries && !bSaved; ++Attempt)
	{
		bSaved = FFileHelper::SaveStringToFile(
		    Wrapped, *ConfigPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_AllowRead
		);
		if (!bSaved)
		{
			FPlatformProcess::Sleep(0.01f);
		}
	}
	if (!bSaved)
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: could not write '%ls'.", *ConfigPath);
		return false;
	}

	const FString AppliedPath = FPaths::Combine(Folder, TEXT("applied.json"));
	const double Deadline = FPlatformTime::Seconds() + ConfigTimeoutSeconds;
	while (FPlatformTime::Seconds() < Deadline)
	{
		FString AppliedText;
		if (LoadSharedFile(AppliedPath, AppliedText))
		{
			const TSharedPtr<FJsonObject> Applied = ParseObject(AppliedText);
			int32 AppliedSequence = 0;
			if (Applied.IsValid() && Applied->TryGetNumberField(TEXT("sequence"), AppliedSequence) && AppliedSequence == ConfigSequence)
			{
				FString Error;
				if (Applied->TryGetStringField(TEXT("error"), Error))
				{
					UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: config rejected: %ls", *Error);
					return false;
				}
				return true;
			}
		}
		if (!FPlatformProcess::IsProcRunning(Process))
		{
			UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: exited. Log:\n%ls", *ReadServerLog());
			return false;
		}
		FPlatformProcess::Sleep(0.01f);
	}

	UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: config %d not taken after %.0f s.", ConfigSequence, ConfigTimeoutSeconds);
	return false;
}

bool FArtifactMockServer::GetRequests(TArray<FArtifactMockRequest>& OutRequests) const
{
	using namespace UE::ArtifactDownloadManager::MockServerPrivate;

	OutRequests.Reset();
	TArray<FString> Lines;
	if (!ReadRequestLines(Lines))
	{
		return false;
	}
	for (int32 Index = RequestLinesToSkip; Index < Lines.Num(); ++Index)
	{
		FArtifactMockRequest Request;
		if (!ParseRequest(Lines[Index], Request))
		{
			UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: bad request log line: %ls", *Lines[Index]);
			return false;
		}
		OutRequests.Add(MoveTemp(Request));
	}
	return true;
}

bool FArtifactMockServer::GetRequests(const FStringView Call, TArray<FArtifactMockRequest>& OutRequests) const
{
	if (!GetRequests(OutRequests))
	{
		return false;
	}
	OutRequests.RemoveAll(
	    [Call](const FArtifactMockRequest& Request)
	    {
		    return !FStringView(Request.Call).Equals(Call, ESearchCase::CaseSensitive);
	    }
	);
	return true;
}

void FArtifactMockServer::ClearRequests()
{
	TArray<FString> Lines;
	if (ReadRequestLines(Lines))
	{
		RequestLinesToSkip = Lines.Num();
	}
}

bool FArtifactMockServer::ReadRequestLines(TArray<FString>& OutLines) const
{
	using namespace UE::ArtifactDownloadManager::MockServerPrivate;

	OutLines.Reset();
	if (Folder.IsEmpty())
	{
		return false;
	}
	const FString RequestLogPath = FPaths::Combine(Folder, TEXT("requests.jsonl"));
	if (!FPaths::FileExists(RequestLogPath))
	{
		// No request yet.
		return true;
	}
	FString Text;
	if (!LoadSharedFile(RequestLogPath, Text))
	{
		UE_LOGF(LogArtifactDownloadManager, Error, "Mock server: could not read '%ls'.", *RequestLogPath);
		return false;
	}

	// Drop a last line that is still being written.
	int32 LastNewline = INDEX_NONE;
	if (!Text.FindLastChar(TEXT('\n'), LastNewline))
	{
		return true;
	}
	Text.LeftInline(LastNewline + 1);
	Text.ParseIntoArray(OutLines, TEXT("\n"), true);
	return true;
}

FString FArtifactMockServer::ReadServerLog() const
{
	using namespace UE::ArtifactDownloadManager::MockServerPrivate;

	FString Text;
	if (Folder.IsEmpty() || !LoadSharedFile(FPaths::Combine(Folder, TEXT("server.log")), Text))
	{
		return TEXT("(no server.log)");
	}
	return Text;
}

#endif // WITH_DEV_AUTOMATION_TESTS
