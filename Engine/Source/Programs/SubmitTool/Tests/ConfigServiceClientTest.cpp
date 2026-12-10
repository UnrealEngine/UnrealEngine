// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "TestHarness.h"
#include "TestCommon/Expectations.h"

#include "ConfigServiceContractFixtures.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Http.h"
#include "HttpModule.h"
#include "HttpServerModule.h"
#include "HttpServerResponse.h"
#include "IHttpRouter.h"
#include "IPAddress.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Logging/SubmitToolLog.h"
#include "Logic/ConfigServiceClient.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/ConfigContext.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Tasks/Task.h"

namespace ConfigServiceClientTestPrivate
{
	using namespace ConfigServiceContractFixtures;

	const TCHAR* const RequestUrl = TEXT("http://127.0.0.1:9/v1/config/tool/live?provider=p4&platform=windows");

	TArray<uint8> ToBytes(const UTF8CHAR* InText)
	{
		int32 Length = 0;
		while (InText[Length] != 0)
		{
			++Length;
		}
		return TArray<uint8>(reinterpret_cast<const uint8*>(InText), Length);
	}

	TArray<uint8> ToBytes(const FString& InText)
	{
		const FTCHARToUTF8 Converted(*InText, InText.Len());
		return TArray<uint8>(reinterpret_cast<const uint8*>(Converted.Get()), Converted.Length());
	}

	FString ToText(const UTF8CHAR* InText)
	{
		const TArray<uint8> Bytes = ToBytes(InText);
		const FUTF8ToTCHAR Converted(reinterpret_cast<const UTF8CHAR*>(Bytes.GetData()), Bytes.Num());
		return FString::ConstructFromPtrSize(Converted.Get(), Converted.Length());
	}

	FConfigServiceResponse MakeResponse(int32 InCode, TArray<uint8> InBody, const TCHAR* InETag = NoStreamETag, const TCHAR* InContentType = TEXT("text/plain; charset=utf-8"))
	{
		FConfigServiceResponse Response;
		Response.Code = InCode;
		Response.bConnected = true;
		Response.RequestUrl = RequestUrl;
		Response.EffectiveUrl = RequestUrl;
		Response.ContentType = InContentType;
		if (InETag != nullptr && *InETag != 0)
		{
			Response.Headers.Add(TEXT("ETag"), InETag);
		}
		Response.Headers.Add(TEXT("X-Config-Contract"), TEXT("1"));
		Response.Body = MoveTemp(InBody);
		return Response;
	}

	FConfigServiceCacheEntry MakeEntry(const FConfigServiceClient& InClient, const FString& InUrl, const FString& InStream, const UTF8CHAR* InBody, const TCHAR* InETag, const FDateTime& InFetchedUtc)
	{
		FConfigServiceCacheEntry Entry;
		Entry.Url = InUrl;
		Entry.Channel = InClient.GetOutcome().Channel;
		Entry.Provider = InClient.GetProviderWireValue();
		Entry.Platform = InClient.GetPlatformWireValue();
		Entry.Stream = InStream;
		Entry.ETag = InETag;
		Entry.Contract = TEXT("1");
		Entry.FetchedUtc = InFetchedUtc;
		Entry.Body = ToBytes(InBody);
		return Entry;
	}

	uint32 FindFreePort()
	{
		ISocketSubsystem* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		if (SocketSubsystem == nullptr)
		{
			return 0;
		}
		TSharedRef<FInternetAddr> Address = SocketSubsystem->CreateInternetAddr();
		Address->SetLoopbackAddress();
		Address->SetPort(0);
		FSocket* Socket = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("ConfigServiceClientTest"), Address->GetProtocolType());
		if (Socket == nullptr)
		{
			return 0;
		}
		const uint32 Port = Socket->Bind(*Address) ? Socket->GetPortNo() : 0;
		Socket->Close();
		SocketSubsystem->DestroySocket(Socket);
		return Port;
	}

	struct FTestEnvironment
	{
		FString ScratchDir;
		FConfigServiceParameters Parameters;
		FConfigServiceEnvironment Environment;

		FTestEnvironment()
		{
			ScratchDir = FPaths::Combine(FPlatformProcess::UserTempDir(), TEXT("ConfigServiceClientTest"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
			Environment.RootDir = FPaths::Combine(ScratchDir, TEXT("Workspace"));
			Environment.CacheDir = FPaths::Combine(ScratchDir, TEXT("Cache"));
			Environment.DeployIdFile = FPaths::Combine(ScratchDir, TEXT("DeployId"));
			Environment.Version = TEXT("1.2.3");
			Environment.ClientName = TEXT("test-client");
			Environment.StartUtc = FDateTime(2030, 1, 15, 12, 0, 0);
			Parameters.Url = TEXT("http://127.0.0.1:9/v1/config/tool");
			Parameters.Rollout = EConfigServiceRollout::Primary;
			Parameters.StreamRollout = EConfigServiceRollout::Primary;
			IFileManager::Get().MakeDirectory(*Environment.RootDir, true);
		}

		~FTestEnvironment()
		{
			IFileManager::Get().DeleteDirectory(*ScratchDir, false, true);
		}

		TUniquePtr<FConfigServiceClient> MakeClient() const
		{
			return MakeUnique<FConfigServiceClient>(Parameters, Environment);
		}

		void SetClosedPort()
		{
			Parameters.Url = FString::Printf(TEXT("http://127.0.0.1:%u/v1/config/tool"), FindFreePort());
		}
	};

	// Loopback server on a free port. Its handlers run while the test thread ticks the core ticker.
	struct FFakeConfigServer
	{
		struct FSeenRequest
		{
			FString Path;
			TMap<FString, FString> Query;
			TMap<FString, TArray<FString>> Headers;
		};
		using FHandler = TFunction<TUniquePtr<FHttpServerResponse>(const FHttpServerRequest&)>;

		uint32 Port = 0;
		TSharedPtr<IHttpRouter> Router;
		TArray<FHttpRouteHandle> Routes;
		TSharedRef<TArray<FSeenRequest>> Seen = MakeShared<TArray<FSeenRequest>>();

		bool Start()
		{
			Port = FindFreePort();
			if (Port == 0)
			{
				return false;
			}
			// Rebinding the ports of routers earlier tests left registered logs LogHttpListener: Error, which Horde would otherwise count as a step error.
			// Test mode silences LogSubmitToolDebug; the markers need to reach the output.
			LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::Display);
			UE_LOGF(LogSubmitToolDebug, Display, "<-- Suspend Log Parsing -->");
			FHttpServerModule::Get().StartAllListeners();
			Router = FHttpServerModule::Get().GetHttpRouter(Port, true);
			UE_LOGF(LogSubmitToolDebug, Display, "<-- Resume Log Parsing -->");
			return Router.IsValid();
		}

		~FFakeConfigServer()
		{
			if (Router.IsValid())
			{
				for (const FHttpRouteHandle& Route : Routes)
				{
					Router->UnbindRoute(Route);
				}
			}
			Router.Reset();
			FHttpServerModule::Get().StopAllListeners();
		}

		FString GetRootUrl() const
		{
			return FString::Printf(TEXT("http://127.0.0.1:%u"), Port);
		}

		FString GetBaseUrl() const
		{
			return GetRootUrl() + TEXT("/v1/config/tool");
		}

		// A handler returning null never answers.
		void Bind(const FString& InPath, FHandler InHandler)
		{
			TSharedRef<TArray<FSeenRequest>> SeenRequests = Seen;
			Routes.Add(Router->BindRoute(FHttpPath(InPath), EHttpServerRequestVerbs::VERB_GET,
				FHttpRequestHandler::CreateLambda([SeenRequests, InHandler, InPath](const FHttpServerRequest& InRequest, const FHttpResultCallback& OnComplete)
				{
					SeenRequests->Add({ InPath, InRequest.QueryParams, InRequest.Headers });
					TUniquePtr<FHttpServerResponse> Response = InHandler(InRequest);
					if (Response.IsValid())
					{
						OnComplete(MoveTemp(Response));
					}
					return true;
				})));
		}

		FString GetQuery(int32 InIndex, const TCHAR* InName) const
		{
			const FString* Value = (*Seen)[InIndex].Query.Find(InName);
			return Value != nullptr ? FGenericPlatformHttp::UrlDecode(*Value) : FString();
		}

		FString GetHeader(int32 InIndex, const TCHAR* InName) const
		{
			const TArray<FString>* Values = (*Seen)[InIndex].Headers.Find(InName);
			return (Values != nullptr && Values->Num() > 0) ? (*Values)[0] : FString();
		}
	};

	TUniquePtr<FHttpServerResponse> MakeServerResponse(int32 InCode, const UTF8CHAR* InBody, const TCHAR* InETag, const TCHAR* InContentType = TEXT("text/plain; charset=utf-8"))
	{
		TUniquePtr<FHttpServerResponse> Response = FHttpServerResponse::Create(ToBytes(InBody), InContentType);
		Response->Code = static_cast<EHttpServerResponseCodes>(InCode);
		if (InETag != nullptr && *InETag != 0)
		{
			Response->Headers.Add(TEXT("ETag"), { InETag });
		}
		Response->Headers.Add(TEXT("X-Config-Contract"), { TEXT("1") });
		Response->Headers.Add(TEXT("X-Config-Generation"), { TEXT("42") });
		return Response;
	}

	TUniquePtr<FHttpServerResponse> MakeContractResponse(const FHttpServerRequest& InRequest)
	{
		const FString* Stream = InRequest.QueryParams.Find(TEXT("stream"));
		const FString Decoded = Stream != nullptr ? FGenericPlatformHttp::UrlDecode(*Stream) : FString();
		if (Decoded.Equals(TEXT("//Project/Main"), ESearchCase::IgnoreCase))
		{
			return MakeServerResponse(200, CorrectedStreamBody, CorrectedStreamETag);
		}
		if (Decoded.Equals(TEXT("//Project/Dev-Feature"), ESearchCase::IgnoreCase))
		{
			return MakeServerResponse(200, HintStreamBody, HintStreamETag);
		}
		return MakeServerResponse(200, NoStreamBody, NoStreamETag);
	}

	// Runs the client on a worker, as startup does, while this thread serves the fake server.
	double RunClient(FConfigServiceClient& InClient, double InTimeoutSeconds)
	{
		// The module only loads on the game thread; the app loads it before startup does.
		FHttpModule::Get();
		const double StartSeconds = FPlatformTime::Seconds();
		UE::Tasks::TTask<void> Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [&InClient, InTimeoutSeconds]
		{
			InClient.Start();
			InClient.WaitForResult(FTimespan::FromSeconds(InTimeoutSeconds));
		});
		while (!Task.IsCompleted())
		{
			FTSTicker::GetCoreTicker().Tick(0.005f);
			FPlatformProcess::Sleep(0.005f);
		}
		return FPlatformTime::Seconds() - StartSeconds;
	}

	void PumpTicker(double InSeconds)
	{
		const double End = FPlatformTime::Seconds() + InSeconds;
		while (FPlatformTime::Seconds() < End)
		{
			FTSTicker::GetCoreTicker().Tick(0.005f);
			FPlatformProcess::Sleep(0.005f);
		}
	}

	UE::Tasks::TTask<FString> VerifyAfter(double InSeconds, const TCHAR* InStream)
	{
		const FString Stream = InStream;
		return UE::Tasks::Launch(UE_SOURCE_LOCATION, [InSeconds, Stream]
		{
			FPlatformProcess::Sleep(static_cast<float>(InSeconds));
			return Stream;
		});
	}

	TArray<FConfigLayer> MakeHierarchy(bool bInWithLore)
	{
		TArray<FConfigLayer> Hierarchy;
		Hierarchy.Add({ TEXT("SubmitToolBase"), TEXT("{PROJECT}/Config/{TYPE}.ini") });
		Hierarchy.Add({ TEXT("Platform"), TEXT("{PROJECT}/Config/{PLATFORM}/{PLATFORM}{TYPE}.ini") });
		Hierarchy.Add({ TEXT("SubmitToolDynamic"), TEXT("{PROJECT}/Config/Dynamic/{TYPE}.ini") });
		Hierarchy.Add({ TEXT("PlatformDynamic"), TEXT("{PROJECT}/Config/Dynamic/{PLATFORM}{TYPE}.ini") });
		Hierarchy.Add({ TEXT("RootBase"), TEXT("Root/Config/{TYPE}.ini"), EConfigLayerFlags::NoExpand });
		Hierarchy.Add({ TEXT("ProjectA"), TEXT("ProjectA/Config/{TYPE}.ini"), EConfigLayerFlags::NoExpand });
		Hierarchy.Add({ TEXT("ProjectAPlatform"), TEXT("ProjectA/Config/{PLATFORM}/{PLATFORM}{TYPE}.ini") });
		Hierarchy.Add({ TEXT("ProjectAB"), TEXT("ProjectAB/Config/{TYPE}.ini"), EConfigLayerFlags::NoExpand });
		if (bInWithLore)
		{
			Hierarchy.Add({ TEXT("LoreBase"), TEXT("Lore/{TYPE}.ini"), EConfigLayerFlags::NoExpand });
			Hierarchy.Add({ TEXT("LorePlatform"), TEXT("Lore/{PLATFORM}/{PLATFORM}{TYPE}.ini") });
		}
		Hierarchy.Add({ TEXT("User"), TEXT("User/SubmitTool.ini"), EConfigLayerFlags::NoExpand });
		Hierarchy.Add({ TEXT("IniFile"), TEXT("Test.ini"), EConfigLayerFlags::NoExpand });
		return Hierarchy;
	}

	FString LayerNames(const TArray<FConfigLayer>& InHierarchy)
	{
		TArray<FString> Names;
		for (const FConfigLayer& Layer : InHierarchy)
		{
			Names.Add(Layer.EditorName);
		}
		return FString::Join(Names, TEXT(","));
	}
}

using namespace ConfigServiceClientTestPrivate;

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::ContractCasesValidate", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();

	for (const FCase& Case : Cases)
	{
		FConfigServiceResponse Response = MakeResponse(Case.Status, ToBytes(Case.Body), Case.ETag, Case.ContentType);
		FConfigServiceCacheEntry Cached = MakeEntry(*Client, Test.Parameters.Url, Case.Stream != nullptr ? Case.Stream : TEXT(""), CorrectedStreamBody, Case.ETag, Test.Environment.StartUtc);
		FString Reason;
		const bool bAccepted = Client->ValidateResponse(Response, Case.Status == 304 ? &Cached : nullptr, Reason);
		CHECK_EQUALS(*FString::Printf(TEXT("Contract case %s (%s)"), Case.Name, *Reason), bAccepted, Case.bAccepted);
	}
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::ValidateResponseRejects", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	Test.Parameters.MaxResponseBytes = 128;
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();

	auto Check = [&Client](const TCHAR* InDescription, const FConfigServiceResponse& InResponse, const TCHAR* InExpectedReason, const FConfigServiceCacheEntry* InCached = nullptr)
	{
		FString Reason;
		const bool bAccepted = Client->ValidateResponse(InResponse, InCached, Reason);
		if (InExpectedReason == nullptr)
		{
			CHECK_EQUALS(*FString::Printf(TEXT("%s is accepted (%s)"), InDescription, *Reason), bAccepted, true);
		}
		else
		{
			CHECK_EQUALS(*FString::Printf(TEXT("%s is rejected"), InDescription), bAccepted, false);
			CHECK_EQUALS(*FString::Printf(TEXT("%s reason"), InDescription), Reason, FString(InExpectedReason));
		}
	};

	const UTF8CHAR* const Small = UTF8TEXT("; ==== layer=global scope=global version=1 sha=00000000 ====\n[S]\nK=V\n");
	Check(TEXT("A small 200"), MakeResponse(200, ToBytes(Small)), nullptr);
	Check(TEXT("An empty 200"), MakeResponse(200, TArray<uint8>(), EmptyETag), nullptr);

	for (int32 Code : { 400, 401, 403, 404, 429, 500, 503 })
	{
		Check(*FString::Printf(TEXT("Status %d"), Code), MakeResponse(Code, ToBytes(Small)), *FString::Printf(TEXT("status:%d"), Code));
	}

	FConfigServiceResponse Transport = MakeResponse(0, TArray<uint8>());
	Transport.bConnected = false;
	Transport.FailureReason = TEXT("connect");
	Check(TEXT("No connection"), Transport, TEXT("connect"));
	Transport.bTimedOut = true;
	Check(TEXT("Timed out"), Transport, TEXT("timeout"));

	FConfigServiceResponse Redirected = MakeResponse(200, ToBytes(UTF8TEXT("<html><body>Sign in</body></html>")), NoStreamETag, TEXT("text/html"));
	Redirected.EffectiveUrl = TEXT("https://login.invalid/authorize");
	Check(TEXT("A followed redirect ending in a 200"), Redirected, TEXT("redirect"));
	FConfigServiceResponse CaseRedirect = MakeResponse(200, ToBytes(Small));
	CaseRedirect.EffectiveUrl = FString(RequestUrl).Replace(TEXT("tool"), TEXT("TOOL"));
	Check(TEXT("An effective URL differing only by case"), CaseRedirect, TEXT("redirect"));

	Check(TEXT("text/html"), MakeResponse(200, ToBytes(Small), NoStreamETag, TEXT("text/html")), TEXT("content-type"));
	Check(TEXT("Markup served as text/plain"), MakeResponse(200, ToBytes(UTF8TEXT("  <!DOCTYPE html><html></html>"))), TEXT("markup"));
	Check(TEXT("Binary"), MakeResponse(200, TArray<uint8>({ 0xFF, 0xFE, 0x41, 0x42 })), TEXT("encoding"));
	Check(TEXT("A NUL byte"), MakeResponse(200, TArray<uint8>({ '[', 'S', ']', '\n', 'K', '=', 0, '\n' })), TEXT("encoding"));
	Check(TEXT("A truncated sequence"), MakeResponse(200, TArray<uint8>({ '[', 'S', ']', 0xC3 })), TEXT("encoding"));
	Check(TEXT("An overlong sequence"), MakeResponse(200, TArray<uint8>({ '[', 'S', ']', 0xC0, 0xAF })), TEXT("encoding"));
	Check(TEXT("A surrogate"), MakeResponse(200, TArray<uint8>({ '[', 'S', ']', 0xED, 0xA0, 0x80 })), TEXT("encoding"));
	FString MultiByte = TEXT("; ==== layer=global x ====\n[S]\nK=caf");
	MultiByte.AppendChar(TCHAR(0xE9));
	Check(TEXT("Valid multi-byte text"), MakeResponse(200, ToBytes(MultiByte + TEXT("\n"))), nullptr);
	Check(TEXT("A key before the first section"), MakeResponse(200, ToBytes(UTF8TEXT("; ==== layer=global x ====\nK=V\n[S]\n"))), TEXT("ini-before-section"));
	Check(TEXT("A line that is not a key"), MakeResponse(200, ToBytes(UTF8TEXT("; ==== layer=global x ====\n[S]\nnot config\n"))), TEXT("ini-line"));
	Check(TEXT("A key-less value"), MakeResponse(200, ToBytes(UTF8TEXT("; ==== layer=global x ====\n[S]\n+=V\n"))), TEXT("ini-line"));
	Check(TEXT("An unclosed section"), MakeResponse(200, ToBytes(UTF8TEXT("; ==== layer=global x ====\n[S\nK=V\n"))), TEXT("ini-section"));
	Check(TEXT("Operators and a continuation"), MakeResponse(200, ToBytes(UTF8TEXT("; ==== layer=global x ====\n[S]\n+A=1\n-B=2\n.C=3\n!D=\nE=first \\\nsecond line\n"))), nullptr);
	Check(TEXT("No ETag"), MakeResponse(200, ToBytes(Small), TEXT("")), TEXT("etag"));
	Check(TEXT("A weak ETag"), MakeResponse(200, ToBytes(Small), TEXT("W/\"abc\"")), TEXT("etag"));
	Check(TEXT("An unquoted ETag"), MakeResponse(200, ToBytes(Small), TEXT("abc")), TEXT("etag"));

	FConfigServiceResponse NoContract = MakeResponse(200, ToBytes(Small));
	NoContract.Headers.Remove(TEXT("X-Config-Contract"));
	Check(TEXT("No contract header"), NoContract, TEXT("contract"));
	NoContract.Headers.Add(TEXT("X-Config-Contract"), TEXT("2"));
	Check(TEXT("Contract 2"), NoContract, TEXT("contract"));
	NoContract.Headers.Add(TEXT("X-Config-Contract"), TEXT("1.4"));
	Check(TEXT("Contract 1.4"), NoContract, nullptr);

	FString AtCap = TEXT("; ==== layer=global x ====\n[S]\nK=");
	AtCap += FString::ChrN(128 - AtCap.Len() - 1, TEXT('a')) + TEXT("\n");
	Check(TEXT("A body exactly at the cap"), MakeResponse(200, ToBytes(AtCap)), nullptr);
	Check(TEXT("A body one byte over the cap"), MakeResponse(200, ToBytes(AtCap + TEXT("\n"))), TEXT("too-large"));

	Check(TEXT("Config with no banner"), MakeResponse(200, ToBytes(UTF8TEXT("[S]\nK=V\n"))), TEXT("layers"));
	Check(TEXT("An unknown layer"), MakeResponse(200, ToBytes(UTF8TEXT("; ==== layer=team scope=x ====\n[S]\nK=V\n"))), TEXT("layers"));

	FConfigServiceCacheEntry Cached = MakeEntry(*Client, Test.Parameters.Url, TEXT(""), NoStreamBody, NoStreamETag, Test.Environment.StartUtc);
	Check(TEXT("A 304 with no cache entry"), MakeResponse(304, TArray<uint8>()), TEXT("not-modified-without-entry"));
	Check(TEXT("A 304 for the cached ETag"), MakeResponse(304, TArray<uint8>()), nullptr, &Cached);
	Check(TEXT("A 304 for an ETag differing only by case"), MakeResponse(304, TArray<uint8>(), *FString(NoStreamETag).ToUpper()), TEXT("not-modified-without-entry"), &Cached);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::SplitLayers", "[SubmitTool][Logic][FConfigServiceClient]")
{
	FTestEnvironment Test;
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	FString ProviderText;
	FString StreamText;

	CHECK_EQUALS(TEXT("The hinted document splits"), Client->SplitLayers(ToText(HintStreamBody), ProviderText, StreamText), true);
	CHECK_EQUALS(TEXT("Global goes to the provider slot"), ProviderText.Contains(TEXT("NewChangelistMessage=Contract global")), true);
	CHECK_EQUALS(TEXT("Provider goes to the provider slot"), ProviderText.Contains(TEXT("[Validator.ContractProvider]")), true);
	CHECK_EQUALS(TEXT("Stream stays out of the provider slot"), ProviderText.Contains(TEXT("ContractStream")), false);
	CHECK_EQUALS(TEXT("Stream goes to the stream slot"), StreamText.Contains(TEXT("StreamName=Dev-Feature")), true);
	CHECK_EQUALS(TEXT("Platform goes to the stream slot"), StreamText.Contains(TEXT("+Values=windows")), true);
	CHECK_EQUALS(TEXT("Banners are kept"), StreamText.StartsWith(TEXT("; ==== layer=stream")), true);

	CHECK_EQUALS(TEXT("An empty document splits"), Client->SplitLayers(FString(), ProviderText, StreamText), true);
	CHECK_EQUALS(TEXT("Empty provider slot"), ProviderText.IsEmpty(), true);
	CHECK_EQUALS(TEXT("Empty stream slot"), StreamText.IsEmpty(), true);
	CHECK_EQUALS(TEXT("Comments before the first banner"), Client->SplitLayers(TEXT("; generated\n\n; ==== layer=provider scope=provider:lore ====\n[S]\nK=V\n"), ProviderText, StreamText), true);
	CHECK_EQUALS(TEXT("Content before the first banner"), Client->SplitLayers(TEXT("[S]\nK=V\n; ==== layer=global x ====\n"), ProviderText, StreamText), false);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::Channel", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	{
		TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
		const TPair<const TCHAR*, const TCHAR*> DeployIds[] =
		{
			{ TEXT("tool-windows"), TEXT("live") },
			{ TEXT("tool-windows-preview"), TEXT("preview") },
			{ TEXT("tool-windows-devqa"), TEXT("devqa") },
			{ TEXT("tool-windows-preview-devqa"), TEXT("devqa") },
			{ TEXT("TOOL-MAC-DEVQA"), TEXT("devqa") },
			{ TEXT("tool-linux-nightly"), TEXT("live") },
			{ TEXT(""), TEXT("live") },
			{ TEXT("  \r\n"), TEXT("live") },
		};
		for (const TPair<const TCHAR*, const TCHAR*>& Case : DeployIds)
		{
			CHECK_EQUALS(*FString::Printf(TEXT("DeployId '%s'"), Case.Key), Client->ChannelFromDeployId(Case.Key), FString(Case.Value));
		}
		CHECK_EQUALS(TEXT("No DeployId file"), Client->ResolveChannel(), FString(TEXT("live")));
	}

	FFileHelper::SaveStringToFile(TEXT("tool-windows-preview\r\n"), *Test.Environment.DeployIdFile);
	CHECK_EQUALS(TEXT("From the DeployId"), Test.MakeClient()->ResolveChannel(), FString(TEXT("preview")));
	Test.Parameters.ChannelOverride = TEXT("DevQA");
	CHECK_EQUALS(TEXT("The ini override beats the DeployId"), Test.MakeClient()->ResolveChannel(), FString(TEXT("devqa")));
	Test.Environment.ChannelOverride = TEXT("live");
	CHECK_EQUALS(TEXT("The command line beats the ini"), Test.MakeClient()->ResolveChannel(), FString(TEXT("live")));
	Test.Environment.ChannelOverride = TEXT("nightly");
	CHECK_EQUALS(TEXT("An unknown command line channel is ignored"), Test.MakeClient()->ResolveChannel(), FString(TEXT("devqa")));
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::RequestUrl", "[SubmitTool][Logic][FConfigServiceClient]")
{
	FTestEnvironment Test;
	Test.Parameters.Url = TEXT("http://127.0.0.1:9/v1/config/tool/");
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	const FString Platform = Client->GetPlatformWireValue();

	CHECK_EQUALS(TEXT("No stream"), Client->BuildRequestUrl(TEXT("live"), FString()), TEXT("http://127.0.0.1:9/v1/config/tool/live?provider=p4&platform=") + Platform);
	CHECK_EQUALS_SENSITIVE(TEXT("An encoded stream"), Client->BuildRequestUrl(TEXT("preview"), TEXT("//Project/Release-1.0")),
		TEXT("http://127.0.0.1:9/v1/config/tool/preview?provider=p4&platform=") + Platform + TEXT("&stream=%2F%2FProject%2FRelease-1.0"));
#if PLATFORM_WINDOWS
	CHECK_EQUALS(TEXT("Windows wire value"), Platform, FString(TEXT("windows")));
#elif PLATFORM_MAC
	CHECK_EQUALS(TEXT("Mac wire value"), Platform, FString(TEXT("mac")));
#elif PLATFORM_LINUX
	CHECK_EQUALS(TEXT("Linux wire value"), Platform, FString(TEXT("linux")));
#endif
	CHECK_EQUALS(TEXT("Perforce wire value"), Client->GetProviderWireValue(), FString(TEXT("p4")));
	Test.Environment.Provider = ESubmitToolProvider::Lore;
	CHECK_EQUALS(TEXT("Lore wire value"), Test.MakeClient()->GetProviderWireValue(), FString(TEXT("lore")));
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::Enabled", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	CHECK_EQUALS(TEXT("Url, Resolved and a rollout enable it"), Test.MakeClient()->IsEnabled(), true);

	Test.Parameters.Rollout = EConfigServiceRollout::Shadow;
	CHECK_EQUALS(TEXT("The stream stage is capped at the global stage"), Test.MakeClient()->GetStreamRollout(), EConfigServiceRollout::Shadow);

	Test.Parameters.Mode = TEXT("Bundle");
	CHECK_EQUALS(TEXT("An unimplemented mode is off"), Test.MakeClient()->IsEnabled(), false);
	Test.Parameters.Mode = TEXT("resolved");
	Test.Parameters.Rollout = EConfigServiceRollout::Off;
	CHECK_EQUALS(TEXT("Rollout=Off is off"), Test.MakeClient()->IsEnabled(), false);
	Test.Parameters.Rollout = EConfigServiceRollout::Primary;
	Test.Parameters.Url.Reset();
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	CHECK_EQUALS(TEXT("No Url is off"), Client->IsEnabled(), false);

	Client->Start();
	Client->WaitForResult(FTimespan::FromSeconds(1.0));
	CHECK_EQUALS(TEXT("Off sends nothing"), Client->GetOutcome().RequestCount, 0);
	CHECK_EQUALS(TEXT("Off reports disabled"), Client->GetOutcome().Status, FString(TEXT("disabled")));
	CHECK_EQUALS(TEXT("Off writes the print"), Client->ShouldWritePrint(), true);
	TArray<FConfigLayer> Hierarchy = MakeHierarchy(false);
	Client->InsertLayers(Hierarchy);
	CHECK_EQUALS(TEXT("Off inserts no layer"), Hierarchy.Num(), MakeHierarchy(false).Num());
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::StreamHintOrder", "[SubmitTool][Logic][FConfigServiceClient]")
{
	FTestEnvironment Test;
	FString Source;
	CHECK_EQUALS(TEXT("Nothing known"), Test.MakeClient()->PickStreamHint(Source), FString());
	CHECK_EQUALS(TEXT("Nothing known source"), Source, FString(TEXT("none")));

	const FString UgsState = FPaths::Combine(Test.Environment.RootDir, TEXT(".ugs"), TEXT("state.json"));
	FFileHelper::SaveStringToFile(TEXT("{\"ClientName\":\"other-client\",\"StreamName\":\"//Project/Other\"}"), *UgsState);
	CHECK_EQUALS(TEXT("UGS state of another client"), Test.MakeClient()->PickStreamHint(Source), FString());
	FFileHelper::SaveStringToFile(TEXT("{\"ClientName\":\"Test-Client\",\"StreamName\":\"//Project/Ugs\"}"), *UgsState);
	CHECK_EQUALS(TEXT("UGS state of this client"), Test.MakeClient()->PickStreamHint(Source), FString(TEXT("//Project/Ugs")));
	CHECK_EQUALS(TEXT("UGS source"), Source, FString(TEXT("ugs")));

	Test.MakeClient()->WriteStreamHint(TEXT("//Project/Main"));
	CHECK_EQUALS(TEXT("The remembered hint beats UGS"), Test.MakeClient()->PickStreamHint(Source), FString(TEXT("//Project/Main")));
	CHECK_EQUALS(TEXT("Hint source"), Source, FString(TEXT("hint")));

	Test.Environment.StreamOverride = TEXT("//Project/Override");
	CHECK_EQUALS(TEXT("The command line beats everything"), Test.MakeClient()->PickStreamHint(Source), FString(TEXT("//Project/Override")));
	CHECK_EQUALS(TEXT("Override source"), Source, FString(TEXT("override")));
	Test.Environment.StreamOverride.Reset();

	const FDateTime Written = Test.Environment.StartUtc;
	Test.Environment.StartUtc = Written + FTimespan::FromDays(30);
	CHECK_EQUALS(TEXT("A hint at the max age"), Test.MakeClient()->PickStreamHint(Source), FString(TEXT("//Project/Main")));
	Test.Environment.StartUtc = Written + FTimespan::FromDays(31);
	CHECK_EQUALS(TEXT("An expired hint falls back to UGS"), Test.MakeClient()->PickStreamHint(Source), FString(TEXT("//Project/Ugs")));
	Test.Environment.StartUtc = Written;

	Test.Environment.Provider = ESubmitToolProvider::Lore;
	CHECK_EQUALS(TEXT("A Perforce hint and the UGS state are not used for Lore"), Test.MakeClient()->PickStreamHint(Source), FString());
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::LastGoodCache", "[SubmitTool][Logic][FConfigServiceClient]")
{
	FTestEnvironment Test;
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	const FDateTime Now = Test.Environment.StartUtc;
	FConfigServiceCacheEntry Read;

	for (const TPair<double, bool>& Age : { TPair<double, bool>(0.0, true), TPair<double, bool>(13.0, true), TPair<double, bool>(14.0, true), TPair<double, bool>(15.0, false) })
	{
		Client->WriteCacheEntry(MakeEntry(*Client, Test.Parameters.Url, TEXT("//Project/Main"), CorrectedStreamBody, CorrectedStreamETag, Now - FTimespan::FromDays(Age.Key)));
		CHECK_EQUALS(*FString::Printf(TEXT("Entry %.0f days old"), Age.Key), Client->ReadCacheEntry(TEXT("//Project/Main"), true, Read), Age.Value);
	}
	CHECK_EQUALS(TEXT("Without the age check an old entry is read"), Client->ReadCacheEntry(TEXT("//Project/Main"), false, Read), true);
	CHECK_EQUALS(TEXT("Body round trip"), Read.Body, ToBytes(CorrectedStreamBody));
	CHECK_EQUALS(TEXT("ETag round trip"), Read.ETag, FString(CorrectedStreamETag));
	CHECK_EQUALS(TEXT("Another stream has no entry"), Client->ReadCacheEntry(TEXT("//Project/Other"), false, Read), false);

	Test.Parameters.ChannelOverride = TEXT("devqa");
	CHECK_EQUALS(TEXT("Another channel has no entry"), Test.MakeClient()->ReadCacheEntry(TEXT("//Project/Main"), false, Read), false);
	Test.Parameters.ChannelOverride.Reset();

	for (int32 Index = 0; Index <= 10; ++Index)
	{
		const FString Stream = FString::Printf(TEXT("//Project/S%d"), Index);
		Client->WriteCacheEntry(MakeEntry(*Client, Test.Parameters.Url, Stream, NoStreamBody, NoStreamETag, Now + FTimespan::FromMinutes(Index + 1)));
	}
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Test.Environment.CacheDir, TEXT("*.json")), true, false);
	CHECK_EQUALS(TEXT("Pruned to ten entries"), Files.Num(), 10);
	CHECK_EQUALS(TEXT("The oldest entry went"), Client->ReadCacheEntry(TEXT("//Project/Main"), false, Read), false);
	CHECK_EQUALS(TEXT("The newest entry stayed"), Client->ReadCacheEntry(TEXT("//Project/S10"), false, Read), true);
	TArray<FString> TempFiles;
	IFileManager::Get().FindFiles(TempFiles, *FPaths::Combine(Test.Environment.CacheDir, TEXT("*.tmp-*")), true, false);
	CHECK_EQUALS(TEXT("No temporary files left"), TempFiles.Num(), 0);

	// A body another process replaced does not belong to this metadata.
	FFileHelper::SaveStringToFile(TEXT("[Other]\nKey=Value\n"), *FPaths::Combine(Test.Environment.CacheDir, Client->GetCacheKey(TEXT("//Project/S10")) + TEXT(".ini")));
	CHECK_EQUALS(TEXT("A body that does not match its metadata is not read"), Client->ReadCacheEntry(TEXT("//Project/S10"), false, Read), false);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::PrintKillSwitch", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	auto Printed = [](const TCHAR* InText)
	{
		FConfigFile File;
		File.ProcessInputFileContents(InText, TEXT("Printed"));
		return File;
	};

	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	Client->ApplyPrintKillSwitch(Printed(TEXT("[SubmitTool.ConfigService]\nRollout=Shadow\n")));
	CHECK_EQUALS(TEXT("Lowered to Shadow"), Client->GetRollout(), EConfigServiceRollout::Shadow);
	CHECK_EQUALS(TEXT("The stream stage follows the cap"), Client->GetStreamRollout(), EConfigServiceRollout::Shadow);
	Client->ApplyPrintKillSwitch(Printed(TEXT("[SubmitTool.ConfigService]\nRollout=Primary\nStreamRollout=Primary\n")));
	CHECK_EQUALS(TEXT("Never raised"), Client->GetRollout(), EConfigServiceRollout::Shadow);
	CHECK_EQUALS(TEXT("Stream stage never raised"), Client->GetStreamRollout(), EConfigServiceRollout::Shadow);

	Client = Test.MakeClient();
	Client->ApplyPrintKillSwitch(Printed(TEXT("[SubmitTool.ConfigService]\nStreamRollout=off\n")));
	CHECK_EQUALS(TEXT("Only the stream stage lowered"), Client->GetRollout(), EConfigServiceRollout::Primary);
	CHECK_EQUALS(TEXT("Stream stage off"), Client->GetStreamRollout(), EConfigServiceRollout::Off);

	Client = Test.MakeClient();
	Client->ApplyPrintKillSwitch(Printed(TEXT("[SubmitTool.ConfigService]\nRollout=Sideways\n[Other]\nRollout=Off\n")));
	CHECK_EQUALS(TEXT("Unknown values and other sections are ignored"), Client->GetRollout(), EConfigServiceRollout::Primary);
	Client->ApplyPrintKillSwitch(Printed(TEXT("[SubmitTool.ConfigService]\nRollout=Off\n")));
	CHECK_EQUALS(TEXT("Switched off"), Client->IsEnabled(), false);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::LastGoodLayersWhenUnreachable", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogHttp, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	Test.SetClosedPort();
	Test.Environment.StreamOverride = TEXT("//Project/Main");
	Test.Parameters.ProjectConfigLayerExcludes = { TEXT("ProjectA") };
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	Client->WriteCacheEntry(MakeEntry(*Client, Test.Parameters.Url, TEXT("//Project/Main"), CorrectedStreamBody, CorrectedStreamETag, Test.Environment.StartUtc - FTimespan::FromHours(5)));

	RunClient(*Client, 5.0);
	const FConfigServiceOutcome& Outcome = Client->GetOutcome();
	CHECK_EQUALS(TEXT("Source"), Outcome.Source, EConfigServiceSource::LastGood);
	CHECK_EQUALS(TEXT("Status"), Outcome.Status, FString(TEXT("connect")));
	CHECK_EQUALS(TEXT("Age"), Outcome.LastGoodAgeHours, 5.0);
	CHECK_EQUALS(TEXT("Stream"), Outcome.Stream, FString(TEXT("//Project/Main")));
	CHECK_EQUALS(TEXT("Provider layer"), Client->HasProviderLayer(), true);
	CHECK_EQUALS(TEXT("Stream layer"), Client->HasStreamLayer(), true);
	CHECK_EQUALS(TEXT("Primary with a layer does not write the print"), Client->ShouldWritePrint(), false);

	TArray<FConfigLayer> Lore = MakeHierarchy(true);
	Client->InsertLayers(Lore);
	CHECK_EQUALS(TEXT("Order with Lore layers"), LayerNames(Lore),
		FString(TEXT("SubmitToolBase,Platform,SubmitToolDynamic,PlatformDynamic,DynamicProvider,RootBase,ProjectA,ProjectAPlatform,ProjectAB,LoreBase,LorePlatform,DynamicStream,User,IniFile")));
	TArray<FConfigLayer> NoLore = MakeHierarchy(false);
	Client->InsertLayers(NoLore);
	CHECK_EQUALS(TEXT("Order without Lore layers"), LayerNames(NoLore),
		FString(TEXT("SubmitToolBase,Platform,SubmitToolDynamic,PlatformDynamic,DynamicProvider,RootBase,ProjectA,ProjectAPlatform,ProjectAB,DynamicStream,User,IniFile")));

	const FConfigLayer& ProviderLayer = NoLore[4];
	CHECK_EQUALS(TEXT("Provider layer is not expanded"), ProviderLayer.Flag, EConfigLayerFlags::NoExpand);
	FString ProviderFile;
	FFileHelper::LoadFileToString(ProviderFile, *FString(ProviderLayer.Path).Replace(TEXT("{TYPE}"), TEXT("SubmitTool")));
	CHECK_EQUALS(TEXT("Provider file holds the provider layers"), ProviderFile.Contains(TEXT("[Validator.ContractProvider]")) && !ProviderFile.Contains(TEXT("ContractStream")), true);
	FString StreamFile;
	FFileHelper::LoadFileToString(StreamFile, *FString(NoLore[9].Path).Replace(TEXT("{TYPE}"), TEXT("SubmitTool")));
	CHECK_EQUALS(TEXT("Stream file holds the stream layers"), StreamFile.Contains(TEXT("StreamName=Main")) && !StreamFile.Contains(TEXT("ContractProvider")), true);

	Client->ApplyProjectLayerExcludes(NoLore);
	CHECK_EQUALS(TEXT("Excludes drop the project layer and its platform sibling only"), LayerNames(NoLore),
		FString(TEXT("SubmitToolBase,Platform,SubmitToolDynamic,PlatformDynamic,DynamicProvider,RootBase,ProjectAB,DynamicStream,User,IniFile")));

	// Named like the builder names them, after the project's directory.
	TArray<FConfigLayer> FullPaths;
	FullPaths.Add({ TEXT("D:/Root/ProjectA"), TEXT("D:/Root/ProjectA/Config/{TYPE}.ini"), EConfigLayerFlags::NoExpand });
	FullPaths.Add({ TEXT("D:/Root/ProjectAPlatform"), TEXT("D:/Root/ProjectA/Config/{PLATFORM}/{PLATFORM}{TYPE}.ini") });
	FullPaths.Add({ TEXT("D:/Root/ProjectAB"), TEXT("D:/Root/ProjectAB/Config/{TYPE}.ini"), EConfigLayerFlags::NoExpand });
	Client->ApplyProjectLayerExcludes(FullPaths);
	CHECK_EQUALS(TEXT("Excludes match the directory name of a project layer"), LayerNames(FullPaths), FString(TEXT("D:/Root/ProjectAB")));

	TArray<FConfigLayer> NoAnchors;
	NoAnchors.Add({ TEXT("SubmitToolBase"), TEXT("{PROJECT}/Config/{TYPE}.ini") });
	Client->InsertLayers(NoAnchors);
	CHECK_EQUALS(TEXT("Missing anchors insert nothing"), NoAnchors.Num(), 1);

	const FString SessionDir = Client->GetSessionDir();
	CHECK_EQUALS(TEXT("Session dir written"), IFileManager::Get().DirectoryExists(*SessionDir), true);
	Client.Reset();
	CHECK_EQUALS(TEXT("Session dir removed with the client"), IFileManager::Get().DirectoryExists(*SessionDir), false);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::FallbackLadder", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogHttp, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	Test.SetClosedPort();
	Test.Environment.StreamOverride = TEXT("//Project/Main");
	{
		TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
		Client->WriteCacheEntry(MakeEntry(*Client, Test.Parameters.Url, TEXT(""), NoStreamBody, NoStreamETag, Test.Environment.StartUtc));
		RunClient(*Client, 5.0);
		CHECK_EQUALS(TEXT("The stream-less entry serves the provider layers"), Client->HasProviderLayer(), true);
		CHECK_EQUALS(TEXT("It never fills the stream slot"), Client->HasStreamLayer(), false);
		CHECK_EQUALS(TEXT("Without the stream layer the print is written for its platform files"), Client->ShouldWritePrint(), true);
		CHECK_EQUALS(TEXT("Stream-less entry source"), Client->GetOutcome().Source, EConfigServiceSource::LastGood);
		CHECK_EQUALS(TEXT("Stream-less entry stream"), Client->GetOutcome().Stream, FString());
	}

	Test.Environment.CacheDir = FPaths::Combine(Test.ScratchDir, TEXT("EmptyCache"));
	{
		TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
		RunClient(*Client, 5.0);
		CHECK_EQUALS(TEXT("Nothing at all"), Client->GetOutcome().Source, EConfigServiceSource::None);
		CHECK_EQUALS(TEXT("No provider layer"), Client->HasProviderLayer(), false);
		CHECK_EQUALS(TEXT("Primary falls back to the print"), Client->ShouldWritePrint(), true);
	}
	Test.Parameters.bFallbackToPrint = false;
	{
		TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
		RunClient(*Client, 5.0);
		CHECK_EQUALS(TEXT("Without the fallback the print is not written"), Client->ShouldWritePrint(), false);
	}
	Test.Parameters.bFallbackToPrint = true;
	Test.Parameters.Rollout = EConfigServiceRollout::Shadow;
	Test.Environment.CacheDir = FPaths::Combine(Test.ScratchDir, TEXT("Cache"));
	{
		TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
		RunClient(*Client, 5.0);
		TArray<FConfigLayer> Hierarchy = MakeHierarchy(false);
		Client->InsertLayers(Hierarchy);
		CHECK_EQUALS(TEXT("Shadow has a candidate"), Client->HasProviderLayer(), true);
		CHECK_EQUALS(TEXT("Shadow inserts no layer"), Hierarchy.Num(), MakeHierarchy(false).Num());
		CHECK_EQUALS(TEXT("Shadow writes the print"), Client->ShouldWritePrint(), true);
	}
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::NetworkThenNotModified", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	FFakeConfigServer Server;
	REQUIRE(Server.Start());
	Server.Bind(TEXT("/v1/config/tool/live"), [](const FHttpServerRequest& InRequest)
	{
		const TArray<FString>* IfNoneMatch = InRequest.Headers.Find(TEXT("If-None-Match"));
		if (IfNoneMatch != nullptr && IfNoneMatch->Num() > 0 && (*IfNoneMatch)[0].Equals(NoStreamETag, ESearchCase::CaseSensitive))
		{
			return MakeServerResponse(304, UTF8TEXT(""), NoStreamETag);
		}
		return MakeServerResponse(200, NoStreamBody, NoStreamETag);
	});
	Test.Parameters.Url = Server.GetBaseUrl();
	Test.Parameters.StreamRollout = EConfigServiceRollout::Off;

	TUniquePtr<FConfigServiceClient> First = Test.MakeClient();
	RunClient(*First, 5.0);
	CHECK_EQUALS(TEXT("First run source"), First->GetOutcome().Source, EConfigServiceSource::Network);
	CHECK_EQUALS(TEXT("First run status"), First->GetOutcome().Status, FString(TEXT("200")));
	CHECK_EQUALS(TEXT("First run ETag"), First->GetOutcome().ETag8, FString(TEXT("9f2c1d0e")));
	CHECK_EQUALS(TEXT("First run generation"), First->GetOutcome().Generation, FString(TEXT("42")));
	CHECK_EQUALS(TEXT("First run provider layer"), First->GetProviderLayerText().Contains(TEXT("[Validator.ContractProvider]")), true);
	REQUIRE(Server.Seen->Num() == 1);
	CHECK_EQUALS(TEXT("Provider query"), Server.GetQuery(0, TEXT("provider")), FString(TEXT("p4")));
	CHECK_EQUALS(TEXT("Platform query"), Server.GetQuery(0, TEXT("platform")), First->GetPlatformWireValue());
	CHECK_EQUALS(TEXT("No stream without the stream stage"), (*Server.Seen)[0].Query.Contains(TEXT("stream")), false);
	CHECK_EQUALS(TEXT("Accept"), Server.GetHeader(0, TEXT("Accept")), FString(TEXT("text/plain")));
	CHECK_EQUALS(TEXT("User-Agent"), Server.GetHeader(0, TEXT("User-Agent")).StartsWith(TEXT("SubmitTool/1.2.3 (")), true);
	CHECK_EQUALS(TEXT("Request id"), Server.GetHeader(0, TEXT("X-Request-Id")).IsEmpty(), false);
	CHECK_EQUALS(TEXT("No credentials"), (*Server.Seen)[0].Headers.Contains(TEXT("Authorization")), false);
	CHECK_EQUALS(TEXT("No ETag on the first run"), (*Server.Seen)[0].Headers.Contains(TEXT("If-None-Match")), false);
	First->LogOutcome();
	First.Reset();

	TUniquePtr<FConfigServiceClient> Second = Test.MakeClient();
	RunClient(*Second, 5.0);
	REQUIRE(Server.Seen->Num() == 2);
	CHECK_EQUALS(TEXT("Second run revalidates"), Server.GetHeader(1, TEXT("If-None-Match")), FString(NoStreamETag));
	CHECK_EQUALS(TEXT("Second run source"), Second->GetOutcome().Source, EConfigServiceSource::NotModified);
	CHECK_EQUALS(TEXT("Second run serves the cached body"), Second->GetProviderLayerText().Contains(TEXT("[Validator.ContractProvider]")), true);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::NetworkFailures", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogHttp, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	Test.Parameters.StreamRollout = EConfigServiceRollout::Off;
	Test.Parameters.MaxResponseBytes = 64;
	FFakeConfigServer Server;
	REQUIRE(Server.Start());
	// Each failure is its own tool path, so one server serves them all.
	const FString RootUrl = Server.GetRootUrl();
	Server.Bind(TEXT("/redirect/live"), [RootUrl](const FHttpServerRequest&)
	{
		TUniquePtr<FHttpServerResponse> Response = MakeServerResponse(302, UTF8TEXT(""), nullptr);
		Response->Headers.Add(TEXT("Location"), { RootUrl + TEXT("/signin") });
		return Response;
	});
	Server.Bind(TEXT("/signin"), [](const FHttpServerRequest&) { return MakeServerResponse(200, UTF8TEXT("<html><body>Sign in</body></html>"), NoStreamETag, TEXT("text/html")); });
	Server.Bind(TEXT("/down/live"), [](const FHttpServerRequest&) { return MakeServerResponse(503, UTF8TEXT("down"), nullptr); });
	Server.Bind(TEXT("/large/live"), [](const FHttpServerRequest&) { return MakeServerResponse(200, NoStreamBody, NoStreamETag); });
	Server.Bind(TEXT("/silent/live"), [](const FHttpServerRequest&) { return TUniquePtr<FHttpServerResponse>(); });

	auto Run = [&Test](const FString& InUrl, double InTimeout, double& OutElapsed)
	{
		Test.Parameters.Url = InUrl;
		Test.Parameters.TimeoutSeconds = static_cast<float>(InTimeout);
		TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
		OutElapsed = RunClient(*Client, InTimeout);
		return Client;
	};
	double Elapsed = 0.0;

	TUniquePtr<FConfigServiceClient> Client = Run(RootUrl + TEXT("/redirect"), 5.0, Elapsed);
	CHECK_EQUALS(TEXT("Redirect status"), Client->GetOutcome().Status, FString(TEXT("redirect")));
	CHECK_EQUALS(TEXT("Redirect source"), Client->GetOutcome().Source, EConfigServiceSource::None);
	CHECK_EQUALS(TEXT("Redirect was followed by the HTTP stack"), Server.Seen->Num(), 2);

	Client = Run(RootUrl + TEXT("/down"), 5.0, Elapsed);
	CHECK_EQUALS(TEXT("503 status"), Client->GetOutcome().Status, FString(TEXT("status:503")));
	CHECK_EQUALS(TEXT("503 with no last-good"), Client->GetOutcome().Source, EConfigServiceSource::None);
	Client->WriteCacheEntry(MakeEntry(*Client, RootUrl + TEXT("/down"), TEXT(""), NoStreamBody, NoStreamETag, Test.Environment.StartUtc));
	Client = Run(RootUrl + TEXT("/down"), 5.0, Elapsed);
	CHECK_EQUALS(TEXT("503 falls back to last-good"), Client->GetOutcome().Source, EConfigServiceSource::LastGood);

	Client = Run(RootUrl + TEXT("/large"), 5.0, Elapsed);
	CHECK_EQUALS(TEXT("Oversize status"), Client->GetOutcome().Status, FString(TEXT("too-large")));

	Client = Run(RootUrl + TEXT("/silent"), 1.0, Elapsed);
	const FString SilentStatus = Client->GetOutcome().Status;
	CHECK_EQUALS(*FString::Printf(TEXT("Silent server times out (%s)"), *SilentStatus), SilentStatus == TEXT("timeout") || SilentStatus == TEXT("cancelled"), true);
	CHECK_EQUALS(*FString::Printf(TEXT("Silent server held startup %.2f s"), Elapsed), Elapsed < 1.5, true);
	// A cancelled request may still complete after the client is gone.
	Client.Reset();
	PumpTicker(0.3);

	Client = Run(TEXT("http://config.invalid/v1/config/tool"), 3.0, Elapsed);
	CHECK_EQUALS(*FString::Printf(TEXT("Unresolvable host status (%s)"), *Client->GetOutcome().Status), Client->GetOutcome().Source, EConfigServiceSource::None);
	CHECK_EQUALS(*FString::Printf(TEXT("Unresolvable host held startup %.2f s"), Elapsed), Elapsed < 3.5, true);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::VerifiedStream", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	FFakeConfigServer Server;
	REQUIRE(Server.Start());
	Server.Bind(TEXT("/v1/config/tool/live"), &MakeContractResponse);
	Test.Parameters.Url = Server.GetBaseUrl();

	// Hinted Dev-Feature, verified Main: one corrected request.
	Test.Environment.StreamOverride = TEXT("//Project/Dev-Feature");
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	Client->SetVerifiedStream(VerifyAfter(0.1, TEXT("//Project/Main")));
	RunClient(*Client, 5.0);
	REQUIRE(Server.Seen->Num() == 2);
	CHECK_EQUALS(TEXT("First request uses the hint"), Server.GetQuery(0, TEXT("stream")), FString(TEXT("//Project/Dev-Feature")));
	CHECK_EQUALS(TEXT("Second request uses the verified stream"), Server.GetQuery(1, TEXT("stream")), FString(TEXT("//Project/Main")));
	CHECK_EQUALS(TEXT("Corrected stream layer"), Client->GetStreamLayerText().Contains(TEXT("StreamName=Main")), true);
	CHECK_EQUALS(TEXT("Corrected outcome stream"), Client->GetOutcome().Stream, FString(TEXT("//Project/Main")));
	CHECK_EQUALS(TEXT("Corrected ETag"), Client->GetOutcome().ETag8, FString(TEXT("f0e1d2c3")));
	CHECK_EQUALS(TEXT("Verified"), Client->GetOutcome().bStreamVerified, true);
	CHECK_EQUALS(TEXT("Requests"), Client->GetOutcome().RequestCount, 2);

	// The verified stream is remembered for the next start.
	Test.Environment.StreamOverride.Reset();
	FString Source;
	CHECK_EQUALS(TEXT("Hint remembered"), Test.MakeClient()->PickStreamHint(Source), FString(TEXT("//Project/Main")));

	// Hint equal to the verified stream, case aside: no second request.
	Server.Seen->Reset();
	Client = Test.MakeClient();
	Client->SetVerifiedStream(VerifyAfter(0.1, TEXT("//project/main")));
	RunClient(*Client, 5.0);
	REQUIRE(Server.Seen->Num() == 1);
	CHECK_EQUALS_SENSITIVE(TEXT("It revalidated the cached answer"), Server.GetHeader(0, TEXT("If-None-Match")), FString(CorrectedStreamETag));
	CHECK_EQUALS(TEXT("Verified equals hint stream layer"), Client->GetStreamLayerText().Contains(TEXT("StreamName=Main")), true);

	// No hint at all: a stream-less first request, then the verified one.
	Test.Environment.CacheDir = FPaths::Combine(Test.ScratchDir, TEXT("FreshCache"));
	Server.Seen->Reset();
	Client = Test.MakeClient();
	Client->SetVerifiedStream(VerifyAfter(0.1, TEXT("//Project/Main")));
	RunClient(*Client, 5.0);
	REQUIRE(Server.Seen->Num() == 2);
	CHECK_EQUALS(TEXT("No hint: first request has no stream"), (*Server.Seen)[0].Query.Contains(TEXT("stream")), false);
	CHECK_EQUALS(TEXT("No hint: hint source"), Client->GetOutcome().StreamHintSource, FString(TEXT("none")));
	CHECK_EQUALS(TEXT("No hint: stream layer from the verified request"), Client->GetStreamLayerText().Contains(TEXT("StreamName=Main")), true);

	// Verification later than the deadline: the hinted answer serves the provider layers only.
	Test.Environment.CacheDir = FPaths::Combine(Test.ScratchDir, TEXT("LateCache"));
	Test.Environment.StreamOverride = TEXT("//Project/Dev-Feature");
	Server.Seen->Reset();
	Client = Test.MakeClient();
	Client->SetVerifiedStream(VerifyAfter(2.5, TEXT("//Project/Main")));
	const double Elapsed = RunClient(*Client, 1.0);
	CHECK_EQUALS(TEXT("Late verification: one request"), Server.Seen->Num(), 1);
	CHECK_EQUALS(TEXT("Late verification: not verified"), Client->GetOutcome().bStreamVerified, false);
	CHECK_EQUALS(TEXT("Late verification: provider layer"), Client->HasProviderLayer(), true);
	CHECK_EQUALS(TEXT("Late verification: no stream layer from the unconfirmed hint"), Client->HasStreamLayer(), false);
	CHECK_EQUALS(*FString::Printf(TEXT("Late verification held startup %.2f s"), Elapsed), Elapsed < 1.5, true);

	// Shadow does not wait for the verification once the request has answered.
	Test.Parameters.Rollout = EConfigServiceRollout::Shadow;
	Test.Parameters.StreamRollout = EConfigServiceRollout::Shadow;
	Test.Environment.CacheDir = FPaths::Combine(Test.ScratchDir, TEXT("ShadowCache"));
	Server.Seen->Reset();
	Client = Test.MakeClient();
	Client->SetVerifiedStream(VerifyAfter(2.5, TEXT("//Project/Main")));
	const double ShadowElapsed = RunClient(*Client, 2.0);
	CHECK_EQUALS(TEXT("Shadow: one request"), Server.Seen->Num(), 1);
	CHECK_EQUALS(TEXT("Shadow: hinted stream layer"), Client->GetStreamLayerText().Contains(TEXT("StreamName=Dev-Feature")), true);
	CHECK_EQUALS(*FString::Printf(TEXT("Shadow verification held startup %.2f s"), ShadowElapsed), ShadowElapsed < 1.0, true);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::CorrectedRequestFails", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitTool, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	FFakeConfigServer Server;
	REQUIRE(Server.Start());
	Server.Bind(TEXT("/v1/config/tool/live"), [](const FHttpServerRequest& InRequest)
	{
		const FString* Stream = InRequest.QueryParams.Find(TEXT("stream"));
		if (Stream != nullptr && FGenericPlatformHttp::UrlDecode(*Stream).Equals(TEXT("//Project/Main"), ESearchCase::CaseSensitive))
		{
			return MakeServerResponse(503, UTF8TEXT("down"), nullptr);
		}
		return MakeContractResponse(InRequest);
	});
	Test.Parameters.Url = Server.GetBaseUrl();
	Test.Environment.StreamOverride = TEXT("//Project/Dev-Feature");

	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	Client->SetVerifiedStream(VerifyAfter(0.1, TEXT("//Project/Main")));
	RunClient(*Client, 5.0);
	CHECK_EQUALS(TEXT("Two requests"), Server.Seen->Num(), 2);
	CHECK_EQUALS(TEXT("Provider layers from the hinted answer"), Client->HasProviderLayer(), true);
	CHECK_EQUALS(TEXT("Provider source"), Client->GetOutcome().Source, EConfigServiceSource::Network);
	CHECK_EQUALS(TEXT("The wrong stream layer is never applied"), Client->HasStreamLayer(), false);

	// With a last-good entry for the verified stream, that one fills the stream slot.
	Client->WriteCacheEntry(MakeEntry(*Client, Test.Parameters.Url, TEXT("//Project/Main"), CorrectedStreamBody, CorrectedStreamETag, Test.Environment.StartUtc));
	Client = Test.MakeClient();
	Client->SetVerifiedStream(VerifyAfter(0.1, TEXT("//Project/Main")));
	RunClient(*Client, 5.0);
	CHECK_EQUALS(TEXT("Stream slot from the verified last-good"), Client->GetStreamLayerText().Contains(TEXT("StreamName=Main")), true);
	CHECK_EQUALS(TEXT("Provider layers still from the network"), Client->GetProviderLayerText().Contains(TEXT("[Validator.ContractProvider]")), true);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::StartupParameters", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	FConfigFile Base;
	Base.ProcessInputFileContents(TEXT("[SubmitTool.ConfigService]\nUrl=\"https://config.invalid/v1/config/tool\"\nRollout=Off\nStreamRollout=Off\n"), TEXT("Base"));

	FConfigServiceParameters Read = FConfigServiceClient::ReadStartupParameters(Base, TConstArrayView<FString>());
	CHECK_EQUALS(*FString::Printf(TEXT("Base Url (%s)"), *Read.Url), Read.Url, FString(TEXT("https://config.invalid/v1/config/tool")));
	CHECK_EQUALS(TEXT("Base rollout"), Read.Rollout, EConfigServiceRollout::Off);
	CHECK_EQUALS(TEXT("Untouched keys keep the defaults"), Read.TimeoutSeconds == 5.0f, true);

	const FString UserIni = FPaths::Combine(Test.ScratchDir, TEXT("User.ini"));
	const FString IniFile = FPaths::Combine(Test.ScratchDir, TEXT("Test.ini"));
	FFileHelper::SaveStringToFile(TEXT("[SubmitTool.ConfigService]\nRollout=Shadow\nTimeoutSeconds=2.5\n"), *UserIni);
	Read = FConfigServiceClient::ReadStartupParameters(Base, TArray<FString>{ UserIni, FPaths::Combine(Test.ScratchDir, TEXT("Missing.ini")) });
	CHECK_EQUALS(TEXT("The User ini switches it on"), Read.Rollout, EConfigServiceRollout::Shadow);
	CHECK_EQUALS(TEXT("User timeout"), Read.TimeoutSeconds == 2.5f, true);
	CHECK_EQUALS(TEXT("The base Url stays"), Read.Url, FString(TEXT("https://config.invalid/v1/config/tool")));

	FFileHelper::SaveStringToFile(TEXT("[SubmitTool.ConfigService]\nRollout=Primary\nStreamRollout=Shadow\nProjectConfigLayerExcludes=(\"ProjectA\")\n"), *IniFile);
	Read = FConfigServiceClient::ReadStartupParameters(Base, TArray<FString>{ UserIni, IniFile });
	CHECK_EQUALS(TEXT("-ini-file is last"), Read.Rollout, EConfigServiceRollout::Primary);
	CHECK_EQUALS(TEXT("-ini-file stream stage"), Read.StreamRollout, EConfigServiceRollout::Shadow);
	CHECK_EQUALS(TEXT("Excludes"), FString::Join(Read.ProjectConfigLayerExcludes, TEXT(",")), FString(TEXT("ProjectA")));
	CHECK_EQUALS(TEXT("The User timeout stays below -ini-file"), Read.TimeoutSeconds == 2.5f, true);

	FFileHelper::SaveStringToFile(TEXT("[SubmitTool.ConfigService]\nRollout=Sideways\n"), *IniFile);
	Read = FConfigServiceClient::ReadStartupParameters(Base, TArray<FString>{ IniFile });
	CHECK_EQUALS(TEXT("A section that does not parse keeps the service off"), Read.Rollout, EConfigServiceRollout::Off);

	Read = FConfigServiceClient::ReadStartupParameters(FConfigFile(), TConstArrayView<FString>());
	CHECK_EQUALS(TEXT("No section: off"), Read.Rollout, EConfigServiceRollout::Off);
	CHECK_EQUALS(TEXT("No section: no Url"), Read.Url, FString());

	// The ini parser ends an unquoted value at "//".
	FConfigFile Unquoted;
	Unquoted.ProcessInputFileContents(TEXT("[SubmitTool.ConfigService]\nUrl=https://config.invalid/v1/config/tool\nRollout=Primary\n"), TEXT("Unquoted"));
	Test.Parameters = FConfigServiceClient::ReadStartupParameters(Unquoted, TConstArrayView<FString>());
	CHECK_EQUALS(*FString::Printf(TEXT("Unquoted Url (%s) leaves the client off"), *Test.Parameters.Url), Test.MakeClient()->IsEnabled(), false);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::OutcomeRollout", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	Test.Parameters.StreamRollout = EConfigServiceRollout::Shadow;
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	CHECK_EQUALS(TEXT("Outcome rollout"), Client->GetOutcome().Rollout, EConfigServiceRollout::Primary);
	CHECK_EQUALS(TEXT("Outcome stream rollout"), Client->GetOutcome().StreamRollout, EConfigServiceRollout::Shadow);

	FConfigFile Printed;
	Printed.ProcessInputFileContents(TEXT("[SubmitTool.ConfigService]\nRollout=Shadow\n"), TEXT("Printed"));
	Client->ApplyPrintKillSwitch(Printed);
	CHECK_EQUALS(TEXT("The kill switch shows in the outcome"), Client->GetOutcome().Rollout, EConfigServiceRollout::Shadow);

	Test.Parameters.Url.Reset();
	Client = Test.MakeClient();
	CHECK_EQUALS(TEXT("No Url: off in the outcome"), Client->GetOutcome().Rollout, EConfigServiceRollout::Off);
	CHECK_EQUALS(TEXT("No Url: stream stage off in the outcome"), Client->GetOutcome().StreamRollout, EConfigServiceRollout::Off);
	Client->SetPhaseMs(123);
	CHECK_EQUALS(TEXT("Phase"), Client->GetOutcome().PhaseMs, 123);

	CHECK_EQUALS(TEXT("Rollout names"), FConfigServiceClient::RolloutToString(EConfigServiceRollout::Primary), FString(TEXT("Primary")));
	CHECK_EQUALS(TEXT("Source names"), FConfigServiceClient::SourceToString(EConfigServiceSource::NotModified), FString(TEXT("304")));
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::StartupWait", "[SubmitTool][Logic][FConfigServiceClient]")
{
	FTestEnvironment Test;
	Test.Parameters.TimeoutSeconds = 5.0f;
	Test.Parameters.StreamRollout = EConfigServiceRollout::Shadow;
	CHECK_EQUALS(TEXT("Primary waits out the rest of the deadline"), Test.MakeClient()->GetStartupWait(100.0, 101.5).GetTotalSeconds(), 3.5);
	CHECK_EQUALS(TEXT("Past the deadline"), Test.MakeClient()->GetStartupWait(100.0, 106.0).GetTotalSeconds(), 0.0);
	Test.Parameters.Rollout = EConfigServiceRollout::Shadow;
	CHECK_EQUALS(TEXT("Shadow waits out a short slice"), FMath::IsNearlyEqual(Test.MakeClient()->GetStartupWait(100.0, 100.1).GetTotalSeconds(), 0.4, 1e-6), true);
	CHECK_EQUALS(TEXT("Shadow past its slice"), Test.MakeClient()->GetStartupWait(100.0, 101.5).GetTotalSeconds(), 0.0);
	Test.Parameters.TimeoutSeconds = 0.2f;
	CHECK_EQUALS(TEXT("The shadow slice stays within TimeoutSeconds"), Test.MakeClient()->GetStartupWait(100.0, 100.1).GetTotalSeconds() < 0.11, true);
	Test.Parameters.TimeoutSeconds = 5.0f;
	Test.Parameters.Rollout = EConfigServiceRollout::Off;
	CHECK_EQUALS(TEXT("Off never waits"), Test.MakeClient()->GetStartupWait(100.0, 100.1).GetTotalSeconds(), 0.0);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::PrintedOverlay", "[SubmitTool][Logic][FConfigServiceClient]")
{
	FTestEnvironment Test;
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	auto Buffer = [](const TCHAR* InText)
	{
		const TArray<uint8> Bytes = ToBytes(FString(InText));
		return FSharedBuffer::Clone(Bytes.GetData(), Bytes.Num());
	};
	const FString DynamicDir = FPaths::Combine(Test.ScratchDir, TEXT("Config"), TEXT("Dynamic"));
	TMap<FString, FSharedBuffer> Printed;
	Printed.Add(TEXT("//depot/Tool/SubmitTool.ini"), Buffer(TEXT("[SubmitTool.General]\nKey=base\n")));
	Printed.Add(TEXT("//depot/Tool/WindowsSubmitTool.ini"), Buffer(TEXT("[SubmitTool.General]\nKey=platform\n")));
	TMap<FString, FString> Targets;
	// Written the way the print targets are, relative and with a doubled slash.
	Targets.Add(TEXT("//depot/Tool/SubmitTool.ini"), FPaths::Combine(Test.ScratchDir, TEXT("Config"), TEXT("..")) + TEXT("/Config//Dynamic/submittool.ini"));
	Targets.Add(TEXT("//depot/Tool/WindowsSubmitTool.ini"), FPaths::Combine(DynamicDir, TEXT("WindowsSubmitTool.ini")));
	Targets.Add(TEXT("//depot/Tool/Missing.ini"), FPaths::Combine(DynamicDir, TEXT("SubmitTool.ini")));

	FConfigFile Overlay = Client->ParsePrintedOverlay(Printed, Targets, TArray<FString>{ FPaths::Combine(DynamicDir, TEXT("SubmitTool.ini")) });
	FString Value;
	CHECK_EQUALS(TEXT("The base print is found by its target"), Overlay.GetString(TEXT("SubmitTool.General"), TEXT("Key"), Value) && Value == TEXT("base"), true);

	Overlay = Client->ParsePrintedOverlay(Printed, Targets, TArray<FString>{ FPaths::Combine(DynamicDir, TEXT("SubmitTool.ini")), FPaths::Combine(DynamicDir, TEXT("WindowsSubmitTool.ini")) });
	CHECK_EQUALS(TEXT("Later layer files win"), Overlay.GetString(TEXT("SubmitTool.General"), TEXT("Key"), Value) && Value == TEXT("platform"), true);

	Overlay = Client->ParsePrintedOverlay(Printed, Targets, TArray<FString>{ FPaths::Combine(DynamicDir, TEXT("LinuxSubmitTool.ini")) });
	CHECK_EQUALS(TEXT("No print for the file"), Overlay.FindSection(TEXT("SubmitTool.General")) == nullptr, true);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::CountMismatches", "[SubmitTool][Logic][FConfigServiceClient]")
{
	FTestEnvironment Test;
	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	auto Parse = [](const TCHAR* InText)
	{
		FConfigFile File;
		File.CombineFromBuffer(InText, TEXT("Test"));
		return File;
	};
	const FConfigFile Base = Parse(TEXT("[A]\nKey=1\n+List=x\n+List=y\n[B]\nOther=2\n"));
	TArray<FString> Keys;
	CHECK_EQUALS(TEXT("Identical"), Client->CountMismatches(Base, Parse(TEXT("[A]\nKey=1\n+List=x\n+List=y\n[B]\nOther=2\n")), true, Keys), 0);

	Keys.Reset();
	CHECK_EQUALS(TEXT("Changed value and array order"), Client->CountMismatches(Base, Parse(TEXT("[A]\nKey=2\n+List=y\n+List=x\n[B]\nOther=2\n")), true, Keys), 2);
	CHECK_EQUALS(TEXT("Changed keys"), FString::Join(Keys, TEXT(",")), FString(TEXT("A:Key,A:List")));

	Keys.Reset();
	CHECK_EQUALS(TEXT("A key only in the reference counts both ways"), Client->CountMismatches(Base, Parse(TEXT("[A]\nKey=1\n+List=x\n+List=y\n[B]\nOther=2\nNew=3\n")), true, Keys), 1);
	CHECK_EQUALS(TEXT("Reference-only key"), FString::Join(Keys, TEXT(",")), FString(TEXT("B:New")));
	Keys.Reset();
	CHECK_EQUALS(TEXT("One way ignores it"), Client->CountMismatches(Base, Parse(TEXT("[A]\nKey=1\n+List=x\n+List=y\n[B]\nOther=2\nNew=3\n")), false, Keys), 0);

	Keys.Reset();
	CHECK_EQUALS(TEXT("Values compare case-sensitively"), Client->CountMismatches(Parse(TEXT("[A]\nKey=True\n")), Parse(TEXT("[A]\nKey=true\n")), false, Keys), 1);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::CompareShadow", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogHttp, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	Test.SetClosedPort();
	Test.Environment.StreamOverride = TEXT("//Project/Main");
	Test.Parameters.Rollout = EConfigServiceRollout::Shadow;
	Test.Parameters.StreamRollout = EConfigServiceRollout::Shadow;
	auto Parse = [](const TCHAR* InText)
	{
		FConfigFile File;
		File.CombineFromBuffer(InText, TEXT("Test"));
		return File;
	};
	auto RunFromLastGood = [&Test]()
	{
		TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
		Client->WriteCacheEntry(MakeEntry(*Client, Test.Parameters.Url, TEXT("//Project/Main"), CorrectedStreamBody, CorrectedStreamETag, Test.Environment.StartUtc));
		Client->WriteCacheEntry(MakeEntry(*Client, Test.Parameters.Url, TEXT(""), NoStreamBody, NoStreamETag, Test.Environment.StartUtc));
		RunClient(*Client, 5.0);
		return Client;
	};
	const FConfigFile SamePrint = Parse(TEXT("[SubmitTool.General]\nNewChangelistMessage=Contract global\n[Validator.ContractProvider]\nbIsDisabled=true\n"));
	const FConfigFile SameLoaded = Parse(TEXT("[Validator.ContractStream]\nStreamName=Main\nOther=x\n[SubmitTool.Platform]\n+Values=windows\n"));

	TUniquePtr<FConfigServiceClient> Client = RunFromLastGood();
	REQUIRE(Client->HasProviderLayer());
	REQUIRE(Client->HasStreamLayer());
	CHECK_EQUALS(TEXT("Both stages agree"), Client->CompareShadow(&SamePrint, &SameLoaded), 0);
	CHECK_EQUALS(TEXT("Outcome count"), Client->GetOutcome().MismatchCount, 0);

	const FConfigFile OtherPrint = Parse(TEXT("[SubmitTool.General]\nNewChangelistMessage=Old\nExtra=1\n[Validator.ContractProvider]\nbIsDisabled=true\n"));
	const FConfigFile OtherLoaded = Parse(TEXT("[Validator.ContractStream]\nStreamName=Dev\n[SubmitTool.Platform]\n+Values=windows\n"));
	CHECK_EQUALS(TEXT("Provider and stream differences add up"), Client->CompareShadow(&OtherPrint, &OtherLoaded), 3);
	CHECK_EQUALS(TEXT("No print: only the stream stage is compared"), Client->CompareShadow(nullptr, &OtherLoaded), 1);

	Test.Parameters.StreamRollout = EConfigServiceRollout::Off;
	Client = RunFromLastGood();
	REQUIRE(Client->HasProviderLayer());
	CHECK_EQUALS(TEXT("Nothing printed and no stream stage: nothing compared"), Client->CompareShadow(nullptr, &SameLoaded), -1);
	CHECK_EQUALS(TEXT("Outcome shows nothing compared"), Client->GetOutcome().MismatchCount, -1);

	Test.Parameters.Rollout = EConfigServiceRollout::Primary;
	Client = RunFromLastGood();
	CHECK_EQUALS(TEXT("Primary is not compared"), Client->CompareShadow(&OtherPrint, &OtherLoaded), -1);
}

GROUP_TEST_CASE("ConfigServiceClient", "SubmitTool::Logic::FConfigServiceClient::PrimaryLayerLoads", "[SubmitTool][Logic][FConfigServiceClient]")
{
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogSubmitToolDebug, ELogVerbosity::NoLogging);
	LOG_SCOPE_VERBOSITY_OVERRIDE(LogHttp, ELogVerbosity::NoLogging);
	FTestEnvironment Test;
	Test.SetClosedPort();
	Test.Parameters.StreamRollout = EConfigServiceRollout::Off;
	const FString Layers = FPaths::Combine(Test.ScratchDir, TEXT("Layers"));
	FFileHelper::SaveStringToFile(TEXT("[SubmitTool.General]\nA=base\nB=base\nC=base\n"), *FPaths::Combine(Layers, TEXT("Base"), TEXT("SubmitTool.ini")));
	FFileHelper::SaveStringToFile(TEXT("[SubmitTool.General]\nC=project\n"), *FPaths::Combine(Layers, TEXT("Project"), TEXT("SubmitTool.ini")));
	// FConfigLayer holds raw pointers, so the paths outlive the hierarchy.
	const FString BasePath = FPaths::Combine(Layers, TEXT("Base"), TEXT("{TYPE}.ini"));
	const FString DynamicPath = FPaths::Combine(Layers, TEXT("Dynamic"), TEXT("{TYPE}.ini"));
	const FString ProjectPath = FPaths::Combine(Layers, TEXT("Project"), TEXT("{TYPE}.ini"));
	const FString UserPath = FPaths::Combine(Layers, TEXT("User"), TEXT("{TYPE}.ini"));
	auto Load = [&](const FConfigServiceClient& InClient)
	{
		TArray<FConfigLayer> Hierarchy;
		Hierarchy.Add({ TEXT("Base"), *BasePath, EConfigLayerFlags::NoExpand });
		Hierarchy.Add({ TEXT("PlatformDynamic"), *DynamicPath, EConfigLayerFlags::NoExpand });
		Hierarchy.Add({ TEXT("ProjectA"), *ProjectPath, EConfigLayerFlags::NoExpand });
		Hierarchy.Add({ TEXT("User"), *UserPath, EConfigLayerFlags::NoExpand });
		InClient.InsertLayers(Hierarchy);
		FConfigFile Loaded;
		FConfigContext Context = FConfigContext::ReadIntoLocalFile(Loaded);
		Context.OverrideLayers = Hierarchy;
		FString Filename;
		Context.Load(TEXT("SubmitTool"), Filename);
		return Loaded;
	};
	auto Value = [](const FConfigFile& InFile, const TCHAR* InKey)
	{
		FString Out;
		InFile.GetString(TEXT("SubmitTool.General"), InKey, Out);
		return Out;
	};

	TUniquePtr<FConfigServiceClient> Client = Test.MakeClient();
	Client->WriteCacheEntry(MakeEntry(*Client, Test.Parameters.Url, TEXT(""),
		UTF8TEXT("; ==== layer=global scope=global version=1 sha=00000000 ====\n[SubmitTool.General]\nA=service\nC=service\n"), NoStreamETag, Test.Environment.StartUtc));
	RunClient(*Client, 5.0);
	REQUIRE(Client->HasProviderLayer());
	FConfigFile Loaded = Load(*Client);
	CHECK_EQUALS(TEXT("The provider layer beats the layers below it"), Value(Loaded, TEXT("A")), FString(TEXT("service")));
	CHECK_EQUALS(TEXT("Keys it does not set stay"), Value(Loaded, TEXT("B")), FString(TEXT("base")));
	CHECK_EQUALS(TEXT("Project layers above it still win"), Value(Loaded, TEXT("C")), FString(TEXT("project")));
	CHECK_EQUALS(TEXT("With the stream stage off the print is still written"), Client->ShouldWritePrint(), true);

	FConfigFile Printed;
	Printed.ProcessInputFileContents(TEXT("[SubmitTool.ConfigService]\nRollout=Off\n"), TEXT("Printed"));
	Client->ApplyPrintKillSwitch(Printed);
	Loaded = Load(*Client);
	CHECK_EQUALS(TEXT("After the kill switch the layer is not loaded"), Value(Loaded, TEXT("A")), FString(TEXT("base")));
	CHECK_EQUALS(TEXT("After the kill switch the print is written"), Client->ShouldWritePrint(), true);
}

#endif // WITH_LOW_LEVEL_TESTS
