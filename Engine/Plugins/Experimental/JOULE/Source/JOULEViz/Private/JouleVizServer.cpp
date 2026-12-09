// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULE/Viz/JouleVizServer.h"
#include "JOULE/Viz/JouleVizCapture.h"
#include "JOULE/Viz/JouleVizResources.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "HttpServerModule.h"
#include "IHttpRouter.h"
#include "HttpServerRequest.h"
#include "HttpServerResponse.h"
#include "HttpPath.h"
#include "Misc/CString.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"
#include "JOULECore/Internal/JOULE/Core/JOULE.h"

#include <cstddef>
#include <string>

static constexpr uint16 GJouleVizFoundCode = 302;

static TUniquePtr<FHttpServerResponse> MakeResponse(TArray<uint8>&& Body, const TCHAR* ContentType)
{
	TUniquePtr<FHttpServerResponse> Resp = MakeUnique<FHttpServerResponse>();
	Resp->Code = EHttpServerResponseCodes::Ok;
	Resp->Body = MoveTemp(Body);
	Resp->Headers.Add(TEXT("content-type"), { ContentType });
	Resp->Headers.Add(TEXT("Cache-Control"), { TEXT("no-cache") });
	return Resp;
}

static TUniquePtr<FHttpServerResponse> BytesResponse(const std::string& Bytes, const TCHAR* ContentType)
{
	TArray<uint8> Body;
	Body.Append(reinterpret_cast<const uint8*>(Bytes.data()), static_cast<int32>(Bytes.size()));

	return MakeResponse(MoveTemp(Body), ContentType);
}

static TUniquePtr<FHttpServerResponse> NotFoundResponse()
{
	TUniquePtr<FHttpServerResponse> Resp = MakeUnique<FHttpServerResponse>();
	Resp->Code = EHttpServerResponseCodes::NotFound;

	return Resp;
}

static const TCHAR* ContentTypeForExtension(const FString& Extension)
{
	if (Extension == TEXT("html")) { return TEXT("text/html; charset=utf-8"); }
	if (Extension == TEXT("js"))   { return TEXT("text/javascript; charset=utf-8"); }
	if (Extension == TEXT("css"))  { return TEXT("text/css; charset=utf-8"); }
	if (Extension == TEXT("json") || Extension == TEXT("map")) { return TEXT("application/json; charset=utf-8"); }
	if (Extension == TEXT("svg"))  { return TEXT("image/svg+xml"); }

	return nullptr;
}

static bool IsSafeRelativeAssetPath(const FString& Rel)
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

JOULE::FJouleVizServer::FJouleVizServer(TSharedPtr<FJouleVizCapture> InCapture, uint32 FirstPort, int32 Tries)
	: Capture(InCapture)
{
	const FJouleVizResources Resources = FJouleVizResources::Locate();

	FHttpServerModule& Http = FHttpServerModule::Get();
	Http.StartAllListeners();

	// /index.html redirects to the modular viewer
	TSharedPtr<FJouleVizCapture> Cap = Capture;
	const FHttpRequestHandler IndexHandler = FHttpRequestHandler::CreateLambda([](const FHttpServerRequest&, const FHttpResultCallback& OnComplete)
	{
		TUniquePtr<FHttpServerResponse> Redirect = MakeUnique<FHttpServerResponse>();
		Redirect->Code = static_cast<EHttpServerResponseCodes>(GJouleVizFoundCode);
		Redirect->Headers.Add(TEXT("Location"), { TEXT("/viewer/index.html") });
		Redirect->Headers.Add(TEXT("Cache-Control"), { TEXT("no-cache") });
		OnComplete(MoveTemp(Redirect));
		return true;
	});

	// Probe the ports in order: a null router is an OS bind failure (another process), a null first route is a server of this
	// process already on that router; either way the next port is tried, so two servers never share a port and no state is kept
	for (int32 Try = 0; Try < Tries && !Router.IsValid(); ++Try)
	{
		Port = static_cast<int32>(FirstPort) + Try;
		TSharedPtr<IHttpRouter> Candidate = Http.GetHttpRouter(static_cast<uint32>(Port), /*bFailOnBindFailure*/ true);
		if (!Candidate.IsValid())
		{
			continue;
		}

		const FHttpRouteHandle Index = Candidate->BindRoute(FHttpPath(TEXT("/index.html")), EHttpServerRequestVerbs::VERB_GET, IndexHandler);
		if (!Index.IsValid())
		{
			continue;
		}

		Router = Candidate;
		Routes.Add(Index);
	}

	if (!Router.IsValid())
	{
		JOULE_LOG(Display, Viz, "Failed to bind an HTTP listener (last port tried %d)", Port);
		return;
	}

	FString ViewerDir;
	if (FPaths::DirectoryExists(Resources.ViewerDir))
	{
		ViewerDir = Resources.ViewerDir;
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
			// A non-numeric Last-Event-ID is ignored (full stream)
			int64 LastId = -1;
			for (const TPair<FString, TArray<FString>>& H : Req.Headers)
			{
				const bool bIsLastEventId = H.Key.Compare(TEXT("Last-Event-ID"), ESearchCase::IgnoreCase) == 0;
				if (bIsLastEventId && H.Value.Num() > 0 && H.Value[0].IsNumeric())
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
			// Only the key form: the step/i form was dead in the viewer (blob keys are plain indices)
			FString Key;
			if (const FString* K = Req.QueryParams.Find(TEXT("key"))) { Key = *K; }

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
	JOULE_LOG(Display, Viz, "Serving capture at %ls", *GetUrl());
}

JOULE::FJouleVizServer::~FJouleVizServer()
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
