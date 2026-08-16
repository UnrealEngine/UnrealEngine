// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Public/Viz/JouleVizServer.h"
#include "JOULECore/Public/Viz/JouleVizCapture.h"
#include "HttpServerModule.h"
#include "IHttpRouter.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "HttpPath.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "JOULECore/Internal/Core/JOULE.h"

namespace
{
	TUniquePtr<FHttpServerResponse> MakeResponse(TArray<uint8>&& Body, const TCHAR* ContentType)
	{
		TUniquePtr<FHttpServerResponse> Resp = MakeUnique<FHttpServerResponse>();
		Resp->Code = EHttpServerResponseCodes::Ok;
		Resp->Body = MoveTemp(Body);
		Resp->Headers.Add(TEXT("content-type"), { ContentType });
		Resp->Headers.Add(TEXT("Cache-Control"), { TEXT("no-cache") });
		return Resp;
	}

	TUniquePtr<FHttpServerResponse> TextResponse(const FString& Text, const TCHAR* ContentType)
	{
		FTCHARToUTF8 Utf8(*Text);
		TArray<uint8> Body;
		Body.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());

		return MakeResponse(MoveTemp(Body), ContentType);
	}

	TUniquePtr<FHttpServerResponse> BytesResponse(const std::string& Bytes, const TCHAR* ContentType)
	{
		TArray<uint8> Body;
		Body.Append(reinterpret_cast<const uint8*>(Bytes.data()), static_cast<int32>(Bytes.size()));

		return MakeResponse(MoveTemp(Body), ContentType);
	}

	TUniquePtr<FHttpServerResponse> NotFoundResponse()
	{
		TUniquePtr<FHttpServerResponse> Resp = MakeUnique<FHttpServerResponse>();
		Resp->Code = EHttpServerResponseCodes::NotFound;

		return Resp;
	}

	const TCHAR* ContentTypeForExtension(const FString& Extension)
	{
		if (Extension == TEXT("html")) { return TEXT("text/html; charset=utf-8"); }
		if (Extension == TEXT("js"))   { return TEXT("text/javascript; charset=utf-8"); }
		if (Extension == TEXT("css"))  { return TEXT("text/css; charset=utf-8"); }
		if (Extension == TEXT("json") || Extension == TEXT("map")) { return TEXT("application/json; charset=utf-8"); }
		if (Extension == TEXT("svg"))  { return TEXT("image/svg+xml"); }

		return nullptr;
	}

	bool IsSafeRelativeAssetPath(const FString& Rel)
	{
		if (Rel.IsEmpty() || Rel.Contains(TEXT("..")))
		{
			return false;
		}

		for (const TCHAR C : Rel)
		{
			const bool bOk = (C >= TEXT('a') && C <= TEXT('z')) || (C >= TEXT('A') && C <= TEXT('Z'))
				|| (C >= TEXT('0') && C <= TEXT('9')) || C == TEXT('_') || C == TEXT('-') || C == TEXT('.') || C == TEXT('/');
			if (!bOk)
			{
				return false;
			}
		}

		return true;
	}
}

FJouleVizServer::FJouleVizServer(TSharedPtr<JOULE::FJouleVizCapture> InCapture)
	: Capture(InCapture)
{
	FString HtmlPath;
	if (TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("JOULE")))
	{
		HtmlPath = FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("viewer.html"));
	}

	if (HtmlPath.IsEmpty() || !FPaths::FileExists(HtmlPath))
	{
		const FString Alt = FPaths::Combine(FPaths::EngineDir(),
			TEXT("Plugins/Experimental/JOULE/Resources/viewer.html"));
		if (FPaths::FileExists(Alt))
		{
			HtmlPath = Alt;
		}
	}

	if (!HtmlPath.IsEmpty() && FFileHelper::LoadFileToString(ViewerHtml, *HtmlPath))
	{
		JOULE_LOG(Display, Viz, "Loaded viewer.html (%d bytes) from %hs", ViewerHtml.Len(), TCHAR_TO_UTF8(*HtmlPath));
	}
	else
	{
		JOULE_LOG(Display, Viz, "FAILED to load viewer.html (last tried '%hs') -- serving a placeholder page",
			TCHAR_TO_UTF8(*HtmlPath));
		ViewerHtml = TEXT("<!doctype html><html><body style=\"font:14px monospace;background:#111;color:#ddd;")
			TEXT("padding:2rem\">JOULE viewer.html resource could not be located.</body></html>");
	}

	FHttpServerModule& Http = FHttpServerModule::Get();
	Http.StartAllListeners();

	static uint32 NextPort = 8791;
	for (int32 Try = 0; Try < 64 && !Router.IsValid(); ++Try)
	{
		Port = static_cast<int32>(NextPort++);
		Router = Http.GetHttpRouter(static_cast<uint32>(Port), /*bFailOnBindFailure*/ true);
	}

	if (!Router.IsValid())
	{
		JOULE_LOG(Display, Viz, "Failed to bind an HTTP listener (last port tried %d)", Port);
		return;
	}

	TSharedPtr<JOULE::FJouleVizCapture> Cap = Capture;
	const FString Html = ViewerHtml;

	Routes.Add(Router->BindRoute(FHttpPath(TEXT("/index.html")), EHttpServerRequestVerbs::VERB_GET,
		FHttpRequestHandler::CreateLambda([Html](const FHttpServerRequest&, const FHttpResultCallback& OnComplete)
		{
			OnComplete(TextResponse(Html, TEXT("text/html; charset=utf-8")));
			return true;
		})));

	FString ViewerDir;
	if (TSharedPtr<IPlugin> ViewerPlugin = IPluginManager::Get().FindPlugin(TEXT("JOULE")))
	{
		ViewerDir = FPaths::Combine(ViewerPlugin->GetBaseDir(), TEXT("Resources"), TEXT("viewer"));
	}

	if (ViewerDir.IsEmpty() || !FPaths::DirectoryExists(ViewerDir))
	{
		const FString AltDir = FPaths::Combine(FPaths::EngineDir(), TEXT("Plugins/Experimental/JOULE/Resources/viewer"));
		if (FPaths::DirectoryExists(AltDir))
		{
			ViewerDir = AltDir;
		}
	}

	Routes.Add(Router->BindRoute(FHttpPath(TEXT("/viewer")), EHttpServerRequestVerbs::VERB_GET,
		FHttpRequestHandler::CreateLambda([ViewerDir](const FHttpServerRequest& Req, const FHttpResultCallback& OnComplete)
		{
			FString Rel = Req.RelativePath.GetPath();
			while (Rel.StartsWith(TEXT("/")))
			{
				Rel.RightChopInline(1);
			}
			
			if (Rel.IsEmpty())
			{
				Rel = TEXT("index.html");
			}

			const TCHAR* ContentType = ContentTypeForExtension(FPaths::GetExtension(Rel));
			TArray<uint8> Body;
			if (ViewerDir.IsEmpty() || ContentType == nullptr || !IsSafeRelativeAssetPath(Rel)
				|| !FFileHelper::LoadFileToArray(Body, *FPaths::Combine(ViewerDir, Rel)))
			{
				OnComplete(NotFoundResponse());
				return true;
			}

			OnComplete(MakeResponse(MoveTemp(Body), ContentType));
			return true;
		})));

	Routes.Add(Router->BindRoute(FHttpPath(TEXT("/events")), EHttpServerRequestVerbs::VERB_GET,
		FHttpRequestHandler::CreateLambda([Cap](const FHttpServerRequest& Req, const FHttpResultCallback& OnComplete)
		{
			int64 LastId = -1;
			for (const TPair<FString, TArray<FString>>& H : Req.Headers)
			{
				if (H.Key.Compare(TEXT("Last-Event-ID"), ESearchCase::IgnoreCase) == 0 && H.Value.Num() > 0)
				{
					LastId = FCString::Atoi64(*H.Value[0]);
					break;
				}
			}

			std::string Stream = "retry: 250\n\n";
			{
				FScopeLock Lock(&Cap->LogCs);
				for (size_t i = static_cast<size_t>(LastId + 1); i < Cap->Log.size(); ++i)
				{
					Stream += "id: " + std::to_string(i) + "\ndata: " + Cap->Log[i] + "\n\n";
				}
			}

			OnComplete(BytesResponse(Stream, TEXT("text/event-stream")));
			return true;
		})));

	Routes.Add(Router->BindRoute(FHttpPath(TEXT("/cand")), EHttpServerRequestVerbs::VERB_GET,
		FHttpRequestHandler::CreateLambda([Cap](const FHttpServerRequest& Req, const FHttpResultCallback& OnComplete)
		{
			FString Key;
			if (const FString* K = Req.QueryParams.Find(TEXT("key"))) { Key = *K; }
			else
			{
				const FString* S = Req.QueryParams.Find(TEXT("step"));
				const FString* I = Req.QueryParams.Find(TEXT("i"));
				if (S && I) { Key = *S + TEXT(":") + *I; }
			}

			std::string Body = "[]";
			{
				FScopeLock Lock(&Cap->BlobCs);
				const auto It = Cap->Blobs.find(std::string(TCHAR_TO_UTF8(*Key)));
				if (It != Cap->Blobs.end()) { Body = It->second; }
			}

			OnComplete(BytesResponse(Body, TEXT("application/json")));
			return true;
		})));

	Routes.Add(Router->BindRoute(FHttpPath(TEXT("/bin")), EHttpServerRequestVerbs::VERB_GET,
		FHttpRequestHandler::CreateLambda([Cap](const FHttpServerRequest& Req, const FHttpResultCallback& OnComplete)
		{
			int32 Id = -1;
			if (const FString* V = Req.QueryParams.Find(TEXT("id"))) { Id = FCString::Atoi(**V); }

			std::string Bytes;
			bool bFound = false;
			{
				FScopeLock Lock(&Cap->BinCs);
				const auto It = Cap->Bins.find(Id);
				if (It != Cap->Bins.end()) { Bytes = It->second; bFound = true; }
			}

			if (!bFound)
			{
				TUniquePtr<FHttpServerResponse> NotFound = MakeUnique<FHttpServerResponse>();
				NotFound->Code = EHttpServerResponseCodes::NotFound;
				OnComplete(MoveTemp(NotFound));
				return true;
			}

			OnComplete(BytesResponse(Bytes, TEXT("application/octet-stream")));
			return true;
		})));

	Http.StartAllListeners();
	JOULE_LOG(Display, Viz, "Serving capture at %hs", TCHAR_TO_UTF8(*GetUrl()));
}

FJouleVizServer::~FJouleVizServer()
{
	if (Router.IsValid())
	{
		for (const FHttpRouteHandle& Handle : Routes)
		{
			if (Handle.IsValid())
			{
				Router->UnbindRoute(Handle);
			}
		}
	}

	Routes.Reset();
	Router.Reset();
}
