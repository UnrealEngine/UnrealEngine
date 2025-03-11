// Copyright Epic Games, Inc. All Rights Reserved.

#include "AutoRigService.h"
#include "AutoRigServiceBinding.h"

// web browser
#include "HttpModule.h"
#include "SWebBrowser.h"
#include "WebBrowserModule.h"
#include "IWebBrowserSingleton.h"
#include "IWebBrowserCookieManager.h"
#include "JsonDomBuilder.h"
#include "Interfaces/IHttpResponse.h"
#include "Serialization/BufferArchive.h"
#include "Misc/Base64.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Misc/FileHelper.h"
#include "GenericPlatform/GenericPlatformFile.h"

#include "MetaHumanEulaDialog.h"
#include "HAL/PlatformFileManager.h"
#include "Framework/Application/SlateApplication.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Culture.h"

#define LOCTEXT_NAMESPACE "FAutoRigService"
DEFINE_LOG_CATEGORY_STATIC(LogAutoRigService, Log, All)

DECLARE_DELEGATE_TwoParams(FSessionInfoDelegate, FHttpResponsePtr, bool);
DECLARE_DELEGATE_OneParam(FSolveFinishedImplDelegate, const TArray<uint8>& InData);
DECLARE_DELEGATE_OneParam(SFolveFailedDelegate, ESolveRequestResult InSolveResult);

namespace UE::AutoRigging::Private
{
	TAutoConsoleVariable<FString> CVarServiceUrl
	{
		TEXT("mh.ArsServiceUrl"),
		TEXT("https://metahuman-ars-v4.ucs.on.epicgames.com"),
		TEXT("AutoRig Service endpoint"),
		ECVF_Default
	};

	TAutoConsoleVariable<FString> CVarAuthUrl
	{
		TEXT("mh.ArsServiceAuthUrl"),
		TEXT("https://www.epicgames.com"),
		TEXT("AutoRig Epic auth service endpoint"),
		ECVF_Default
	};

	TAutoConsoleVariable<FString> CVarAuthClientId
	{
		TEXT("mh.ArsServiceAuthClientId"),
		TEXT("xyza7891OORp4qeFMsqG8MGwJLsun9Tb"),
		TEXT("AutoRig Epic auth service client id"),
		ECVF_Default
	};

	TAutoConsoleVariable<float> CVarAutoRigServiceActivityTimeout(
		TEXT("mh.AutoRigServiceActivityTimeout"),
		90.0f,
		TEXT("The time to wait for auto rig service before triggerring activity timeout error."),
		ECVF_Default
	);

	constexpr const TCHAR* MhSessionCookieName = TEXT("mh_ars_session_id.txt");
	constexpr const TCHAR* MhPluginSaveDirectory = TEXT("MhUePlugIn");

	/** Number of vertices of the face mesh on the LOD0. */
	static const int32 FaceMeshVertexCount = 24049;
	/** Number of vertices of the eye mesh on the LOD0. */
	static const int32 EyeMeshVertexCount = 770;

	struct FMeshTargetData
	{
		FMeshTargetData() = default;

		void Initialize(const TArray<FVector3d>& InVertices)
		{
			Xs.Empty(InVertices.Num());
			Ys.Empty(InVertices.Num());
			Zs.Empty(InVertices.Num());

			// convert the input vertices to a packed format so that we can reliably ship them to the service
			// NOTE: this isn't fast, but compared to uploading an processing it is not time critical
			constexpr auto PushPackFunc = [](const double Q, TArray<uint8>& Target)
				{
					const float Float32Point = static_cast<float>(Q);
					const uint8* RawFloat32 = reinterpret_cast<const uint8*>(&Float32Point);
#ifdef PLATFORM_LITTLE_ENDIAN
					Target.Push(RawFloat32[0]);
					Target.Push(RawFloat32[1]);
					Target.Push(RawFloat32[2]);
					Target.Push(RawFloat32[3]);
#else
					Target.Push(RawFloat32[3]);
					Target.Push(RawFloat32[2]);
					Target.Push(RawFloat32[1]);
					Target.Push(RawFloat32[0]);
#endif
				};

			for (const FVector3d& Vertex : InVertices)
			{
				PushPackFunc(Vertex.X, Xs);
				PushPackFunc(Vertex.Y, Ys);
				PushPackFunc(Vertex.Z, Zs);
			}
		}

		TArray<uint8> Xs;
		TArray<uint8> Ys;
		TArray<uint8> Zs;
	};
}

class FAutoRigService::FARServiceImpl
{
public:

	// Returns a http request with a header set
	TSharedRef<IHttpRequest> CreateHttpRequest();

	ESolveRequestResult HttpErrorReporterHelper(const int32 HttpErrorCode) const;

	// Returns a URL to connect to login data
	FString GetARLoginURL();

	// Creates a EULA dialogue and if accepted sends eula accepted request.
	void RequestUserAcceptEULA(FHttpResponsePtr InResponse, bool bSendSolveRequest);

	void SendSolveRequest();

	// A generic http request to communicate with autorig service
	void SendSessionInfoQueryRequest(bool bSendSolveRequest);

	// Sends a request to indicate the user has accepted the EULA. If successfully accepted, the 
	void SendEULAWasAcceptedRequest(bool bSendSolveRequest);

	// Creates a login dialog with browser data
	void ServiceLoginImplementation(bool bSendSolveRequest);

	void CreateLoginBrowserWindow();

	void SetParamsForSolve(FJsonDomBuilder::FObject& Payload) const;

	void RetrieveStoredSessionCookie();

	void ClearBrowserCookies();

	bool bLoginWindowClosedByCode = false;
	FString	SessionId;
	TSharedPtr<SWindow> BrowserWindow;
	TSharedPtr<SWebBrowserView> LoginBrowserContent;
	FTargetSolveParameters	SolveParameters;

	// maps a body type index (/2) to a size attribute
	const int32 BodyTypeIndexToSizeAttribute[3] = { 2, 0, 1 };

	FSolveFinishedImplDelegate OnSolveFinishedImplDelegate;
	FSolveFailedDelegate OnSolveFailedDelegate;
	FSessionInfoDelegate SessionInfoDelegate;

	static UAutorigServiceBrowserBinding* BrowserBinding;
};

UAutorigServiceBrowserBinding* FAutoRigService::FARServiceImpl::BrowserBinding = nullptr;

TSharedRef<IHttpRequest> FAutoRigService::FARServiceImpl::CreateHttpRequest()
{
	const TSharedRef<IHttpRequest> HttpRequest = FHttpModule::Get().CreateRequest();
	HttpRequest->SetHeader(TEXT("User-Agent"), "X-UnrealEngine-Agent");
	HttpRequest->SetActivityTimeout(UE::AutoRigging::Private::CVarAutoRigServiceActivityTimeout.GetValueOnAnyThread());
	return HttpRequest;
}

FString FAutoRigService::FARServiceImpl::GetARLoginURL()
{
	return UE::AutoRigging::Private::CVarAuthUrl.GetValueOnAnyThread() + TEXT("/id/login?client_id=")
		+ UE::AutoRigging::Private::CVarAuthClientId.GetValueOnAnyThread() + TEXT("&response_type=code&redirect_uri=")
		+ UE::AutoRigging::Private::CVarServiceUrl.GetValueOnAnyThread() + TEXT("/redirect-login");
}

ESolveRequestResult FAutoRigService::FARServiceImpl::HttpErrorReporterHelper(const int32 HttpErrorCode) const
{
	ESolveRequestResult Result = ESolveRequestResult::ServerError;
	switch (const int32 ErrorClass = HttpErrorCode / 100)
	{
	case 4:
		switch (HttpErrorCode)
		{
		case EHttpResponseCodes::Denied:
			Result = ESolveRequestResult::Unauthorized;
			break;
		case EHttpResponseCodes::Forbidden:
			Result = ESolveRequestResult::EulaNotAccepted;
			break;
		default:
			Result = ESolveRequestResult::InvalidArguments;
			break;
		}

		break;
	case 5:
		if (HttpErrorCode == EHttpResponseCodes::ServiceUnavail)
		{
			Result = ESolveRequestResult::Busy;
		}

		break;

	default:
		break;
	}

	return Result;
}

void FAutoRigService::FARServiceImpl::ServiceLoginImplementation(bool bSendSolveRequest)
{
	bLoginWindowClosedByCode = false;
	// clear this before we attempt to log in so that we are left in a recoverable state if something fails
	SessionId.Empty();

	ClearBrowserCookies();

	CreateLoginBrowserWindow();
	check(LoginBrowserContent.IsValid());

	if (BrowserBinding == nullptr)
	{
		BrowserBinding = NewObject<UAutorigServiceBrowserBinding>();
		BrowserBinding->SetBindCallback(UAutorigServiceBrowserBinding::FOnAutoRigServiceBindSessionDelegate::CreateLambda([this, bSendSolveRequest]()
		{
			// save a "cookie" with the session ID to provide some session stickiness
			// this cookie contains no sensitive data, it's simply a session handle which may or may not
			// be valid between editor restarts. 
			SessionId = BrowserBinding->GetSessionId();
			FString CookiePath = FPaths::Combine(FPaths::ProjectSavedDir(), UE::AutoRigging::Private::MhPluginSaveDirectory);
			IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
			if (!PlatformFile.DirectoryExists(*CookiePath))
			{
				PlatformFile.CreateDirectory(*CookiePath);
			}
			CookiePath = FPaths::Combine(CookiePath, UE::AutoRigging::Private::MhSessionCookieName);
			FFileHelper::SaveStringToFile(SessionId, *CookiePath, FFileHelper::EEncodingOptions::ForceAnsi);

			// checks if we're good, and if we need to accept the EULA for example, then delegates
			// (ultimately) to OnRequestCompleteDelegate
			SendSessionInfoQueryRequest(bSendSolveRequest);
			UE_LOG(LogAutoRigService, Log, TEXT("You have logged in to autorigging service"));
		}));
	}
	// this binding allows us to call back from JS embedded in the returned HTML document, for example:
	// (js)
	//		window.ue.autorigservicebinding.loginsessionid("SOME_SESSION_ID")
	//
	// (note lowercase!)
	// the snippet above will then invoke UAutorigServiceBrowserBinding::LoginSessionId with "SOME_SESSION_ID"
	//
	LoginBrowserContent->BindUObject(TEXT("AutoRigServiceBinding"), BrowserBinding, true);
}

void FAutoRigService::FARServiceImpl::CreateLoginBrowserWindow()
{
	IWebBrowserModule::Get();
	const FString AuthUrl = GetARLoginURL();

	const TSharedRef<SWebBrowserView> WebBrowserRef = SAssignNew(LoginBrowserContent, SWebBrowserView)
		.InitialURL(AuthUrl)
		.OnBeforePopup_Lambda([this](FString NextUrl, FString Target)
		{
			LoginBrowserContent->LoadURL(NextUrl);
			return true;
		})
		.OnUrlChanged_Lambda([this](const FText& Url)
		{
			const FString RedirectedUrl = Url.ToString();
			if (RedirectedUrl.StartsWith(UE::AutoRigging::Private::CVarServiceUrl.GetValueOnAnyThread()))
			{
				bLoginWindowClosedByCode = true;
				BrowserWindow.Get()->RequestDestroyWindow();
				LoginBrowserContent.Reset();
			}
		})
		.OnLoadError_Lambda([this]()
		{
			SessionId.Empty();
			UE_LOG(LogAutoRigService, Warning, TEXT("OnLoadError"));
		});

	BrowserWindow = SNew(SWindow)
		.Title(FText::FromString(TEXT("Login")))
		.ClientSize(FVector2D(450, 700))
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				WebBrowserRef
			]
		];

	BrowserWindow.Get()->SetOnWindowClosed(FOnWindowClosed::CreateLambda([this](const TSharedRef<SWindow>& Window)
	{
		// If the user closed the window, the log-in has not succeeded.
		if (!bLoginWindowClosedByCode && SessionId.IsEmpty())
		{
			UE_LOG(LogAutoRigService, Warning, TEXT("Login window closed"));
			ClearBrowserCookies();

			OnSolveFailedDelegate.ExecuteIfBound(ESolveRequestResult::LoginFailed);
			LoginBrowserContent->CloseBrowser();
		}
	}));

	FSlateApplication::Get().AddWindow(BrowserWindow.ToSharedRef());
}

void FAutoRigService::FARServiceImpl::RequestUserAcceptEULA(FHttpResponsePtr InResponse, bool bSendSolveRequest)
{
	// EULA is not yet accepted, we need to trigger the EULA flow
	const FString ResponseData = InResponse->GetContentAsString();
	TSharedPtr<FJsonObject> JsonObject = MakeShareable(new FJsonObject);
	const TSharedRef<TJsonReader<TCHAR>> JsonReader = TJsonReaderFactory<TCHAR>::Create(ResponseData);
	if (FJsonSerializer::Deserialize<TCHAR>(JsonReader.Get(), JsonObject) && JsonObject.IsValid())
	{
		static const FString SessionIdFieldName = "session_id";
		static const FString EulaCheckFieldName = "eula";
		check(JsonObject->HasField(SessionIdFieldName) && JsonObject->GetField<EJson::String>(SessionIdFieldName));
		if (JsonObject->HasField(EulaCheckFieldName) && JsonObject->GetField<EJson::String>(EulaCheckFieldName))
		{
			const TSharedPtr<FJsonValue> Eula = JsonObject->GetField<EJson::String>(EulaCheckFieldName);
			const FVector2D EulaWindowSize = FVector2D(1008, 566);

			const TSharedPtr<SWindow> EulaWindow =
				SNew(SWindow)
				.Title(LOCTEXT("MHEula_Title", "End User License Agreement"))
				.ClientSize(EulaWindowSize)
				.MinHeight(EulaWindowSize.Y)
				.MinWidth(EulaWindowSize.X)
				.SizingRule(ESizingRule::UserSized)
				.SupportsMinimize(false)
				.SupportsMaximize(false);

			const TSharedRef<SMetaHumanEulaDialog> EulaDialog =
				SNew(SMetaHumanEulaDialog)
				.ParentWindow(EulaWindow)
				.EulaText(FText::FromString(Eula->AsString()));

			EulaWindow->SetContent(EulaDialog);
			FSlateApplication::Get().AddModalWindow(EulaWindow.ToSharedRef(), FGlobalTabmanager::Get()->GetRootWindow());

			if (EulaDialog->WasEulaAccepted())
			{
				UE_LOG(LogAutoRigService, Display, TEXT("Accepted EULA"));
				SendEULAWasAcceptedRequest(bSendSolveRequest);
			}
			else
			{
				// the server will continue to refuse service until this is accepted, we don't have to do anything here  
				OnSolveFailedDelegate.ExecuteIfBound(ESolveRequestResult::EulaNotAccepted);
			}
		}
	}
}

void FAutoRigService::FARServiceImpl::ClearBrowserCookies()
{
	if (const IWebBrowserSingleton* WebBrowserSingleton = IWebBrowserModule::Get().GetSingleton())
	{
		const TSharedPtr<IWebBrowserCookieManager> CookieManager = WebBrowserSingleton->GetCookieManager();
		if (CookieManager.IsValid())
		{
			CookieManager->DeleteCookies();
		}
	}
}

void FAutoRigService::FARServiceImpl::SetParamsForSolve(FJsonDomBuilder::FObject& Payload) const
{
	constexpr auto SetTargetData = [](FJsonDomBuilder::FObject& PayloadObject, const FString& Prefix, const UE::AutoRigging::Private::FMeshTargetData& TargetData)
	{
		PayloadObject.Set(FString::Printf(TEXT("%s_target_data_x"), *Prefix), FBase64::Encode(reinterpret_cast<const uint8*>(TargetData.Xs.GetData()), TargetData.Xs.Num()));
		PayloadObject.Set(FString::Printf(TEXT("%s_target_data_y"), *Prefix), FBase64::Encode(reinterpret_cast<const uint8*>(TargetData.Ys.GetData()), TargetData.Ys.Num()));
		PayloadObject.Set(FString::Printf(TEXT("%s_target_data_z"), *Prefix), FBase64::Encode(reinterpret_cast<const uint8*>(TargetData.Zs.GetData()), TargetData.Zs.Num()));
	};

	FJsonDomBuilder::FObject Params;
	Params.Set(TEXT("name"), SolveParameters.IdentityName);
	Params.Set(TEXT("texture_preset"), 5);
	Params.Set(TEXT("body_height"), SolveParameters.Height);
	Params.Set(TEXT("body_gender"), (SolveParameters.BodyTypeIndex & 1) ^ 1);
	Params.Set(TEXT("body_size"), BodyTypeIndexToSizeAttribute[SolveParameters.BodyTypeIndex / 2]);
	Params.Set(TEXT("get_deltas"), false);
	Payload.Set(TEXT("params"), Params);
	Payload.Set(TEXT("upload"), SolveParameters.bUpload);
	Payload.Set(TEXT("session_id"), SessionId);

	UE::AutoRigging::Private::FMeshTargetData	FaceTargetData;
	FaceTargetData.Initialize(SolveParameters.ConformedFaceVertices);
	UE::AutoRigging::Private::FMeshTargetData	EyeLeftTargetData;
	EyeLeftTargetData.Initialize(SolveParameters.ConformedLeftEyeVertices);
	UE::AutoRigging::Private::FMeshTargetData	EyeRightTargetData;
	EyeRightTargetData.Initialize(SolveParameters.ConformedRightEyeVertices);

	SetTargetData(Payload, "face", FaceTargetData);
	SetTargetData(Payload, "eye_left", EyeLeftTargetData);
	SetTargetData(Payload, "eye_right", EyeRightTargetData);
}

void FAutoRigService::FARServiceImpl::RetrieveStoredSessionCookie()
{
	// if a session "cookie" is present we might still be able to use it
	FString CookiePath = FPaths::Combine(FPaths::ProjectSavedDir(), UE::AutoRigging::Private::MhPluginSaveDirectory);
	IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
	if (PlatformFile.DirectoryExists(*CookiePath))
	{
		CookiePath = FPaths::Combine(CookiePath, UE::AutoRigging::Private::MhSessionCookieName);
		FFileHelper::LoadFileToString(SessionId, *CookiePath, FFileHelper::EHashOptions::None);
	}
}

void FAutoRigService::FARServiceImpl::SendSolveRequest()
{
	const TSharedRef<IHttpRequest> HttpRequest = CreateHttpRequest();
	HttpRequest->OnProcessRequestComplete().BindLambda([this](FHttpRequestPtr Request, FHttpResponsePtr Response, bool bCompletedOk) 
	{
		int32 ResponseCode = bCompletedOk && Response ? Response->GetResponseCode() : -1;
		if (EHttpResponseCodes::IsOk(ResponseCode))
		{
			OnSolveFinishedImplDelegate.Execute(Response->GetContent());
		}
		else
		{
			ESolveRequestResult SolveError = HttpErrorReporterHelper(ResponseCode);
			OnSolveFailedDelegate.Execute(SolveError);
		}
	});

	HttpRequest->SetURL(UE::AutoRigging::Private::CVarServiceUrl.GetValueOnAnyThread() + TEXT("/autorigservice/solve5"));
	HttpRequest->SetVerb("POST");
	HttpRequest->SetHeader("Content-Type", TEXT("application/json"));
	FJsonDomBuilder::FObject PayloadObject;
	SetParamsForSolve(PayloadObject);

	HttpRequest->SetContentAsString(PayloadObject.ToString());
	HttpRequest->ProcessRequest();
}

void FAutoRigService::FARServiceImpl::SendSessionInfoQueryRequest(bool bSendSolveRequest)
{
	const TSharedRef<IHttpRequest> HttpRequest = CreateHttpRequest();
	const FString Url = UE::AutoRigging::Private::CVarServiceUrl.GetValueOnAnyThread() + TEXT("/autorigservice/sessionInfo");
	HttpRequest->SetURL(Url);
	HttpRequest->SetVerb("POST");
	HttpRequest->SetHeader("Content-Type", TEXT("application/json"));
	HttpRequest->OnProcessRequestComplete().BindLambda([this, bSendSolveRequest](FHttpRequestPtr, FHttpResponsePtr Response, bool bCompletedOk)
	{
		SessionInfoDelegate.ExecuteIfBound(Response, bSendSolveRequest);
	});

	FJsonDomBuilder::FObject PayloadObject;
	const FString& CurrentLanguage = FInternationalization::Get().GetCurrentLanguage()->GetName();

	PayloadObject.Set(TEXT("session_id"), SessionId);
	PayloadObject.Set(TEXT("language"), CurrentLanguage);
	HttpRequest->SetContentAsString(PayloadObject.ToString());
	HttpRequest->ProcessRequest();
}

void FAutoRigService::FARServiceImpl::SendEULAWasAcceptedRequest(bool bSendSolveRequest)
{
	const TSharedRef<IHttpRequest> HttpRequest = CreateHttpRequest();
	const FString Url = UE::AutoRigging::Private::CVarServiceUrl.GetValueOnAnyThread() + TEXT("/autorigservice/eula/accept");
	HttpRequest->SetURL(Url);
	HttpRequest->SetVerb("POST");
	HttpRequest->SetHeader("Content-Type", TEXT("application/json"));
	HttpRequest->OnProcessRequestComplete().BindLambda([this, bSendSolveRequest](FHttpRequestPtr, FHttpResponsePtr Response, bool bCompletedOk)
	{
		if (Response && EHttpResponseCodes::IsOk(Response->GetResponseCode()))
		{
			SessionInfoDelegate.ExecuteIfBound(Response, bSendSolveRequest);
		}
		else
		{
			OnSolveFailedDelegate.ExecuteIfBound(ESolveRequestResult::EulaNotAccepted);
			UE_LOG(LogAutoRigService, Warning, TEXT("Failed to add EULA credentials. You may be required to accept the EULA again"));
		}
	});

	FJsonDomBuilder::FObject PayloadObject;
	PayloadObject.Set(TEXT("session_id"), SessionId);
	HttpRequest->SetContentAsString(PayloadObject.ToString());

	HttpRequest->ProcessRequest();
}

FAutoRigService::FAutoRigService()
{
	Impl = MakePimpl<FARServiceImpl>();

	Impl->SessionInfoDelegate.BindRaw(this, &FAutoRigService::OrchestrateActionFromSessionResponse);

	Impl->OnSolveFinishedImplDelegate.BindLambda([this](const TArray<uint8>& InData) {
		OnSolveRequestFinishedDelegate.ExecuteIfBound(InData);
	});
	Impl->OnSolveFailedDelegate.BindLambda([this](ESolveRequestResult InRequestResult) {
		OnSolveFailedDelegate.ExecuteIfBound(InRequestResult);
	});
}

FAutoRigService::~FAutoRigService()
{
	Impl->SessionInfoDelegate.Unbind();
	Impl.Reset();
}

bool FAutoRigService::IsLoggedIn()
{
	return !Impl->SessionId.IsEmpty();
}

void FAutoRigService::SolveForTarget(const FTargetSolveParameters& InSolveParams)
{
	if (Impl->SessionId.IsEmpty())
	{
		Impl->RetrieveStoredSessionCookie();
	}

	Impl->SolveParameters = InSolveParams;

	// This will send a server request to log in and accept EULA if needed. Once logged a solve request 
	// Will be triggered and the result sent back to identity as a callback of a delegate.
	bool bSendSolveRequest = true;
	Impl->SendSessionInfoQueryRequest(bSendSolveRequest);
}

void FAutoRigService::LogInToService()
{
	if (Impl->SessionId.IsEmpty())
	{
		Impl->RetrieveStoredSessionCookie();
	}

	bool bSendSolveRequest = false;
	Impl->SendSessionInfoQueryRequest(bSendSolveRequest);
}

void FAutoRigService::SendSolveRequest()
{
	OnSolveBeginDelegate.ExecuteIfBound();
	Impl->SendSolveRequest();
}

void FAutoRigService::OrchestrateActionFromSessionResponse(FHttpResponsePtr InResponse, bool bRunSolve)
{
	int32 ResponseCode = InResponse ? InResponse->GetResponseCode() : -1;

	if (EHttpResponseCodes::IsOk(ResponseCode) && bRunSolve)
	{
		// We are logged in and EULA is accepted. Run the solve
		SendSolveRequest();
	}
	else if (ResponseCode == EHttpResponseCodes::Denied)
	{
		// Session Id is no longer valid and we need to re-login
		Impl->ServiceLoginImplementation(bRunSolve);
	}
	else if (ResponseCode == EHttpResponseCodes::Forbidden)
	{
		// Eula has not been accepted. Display the dialog and send the accepted request to db. If accepted this function will be invoked
		Impl->RequestUserAcceptEULA(InResponse, bRunSolve);
	}
	else
	{
		ESolveRequestResult Result = Impl->HttpErrorReporterHelper(ResponseCode);
		OnSolveFailedDelegate.ExecuteIfBound(Result);
	}
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FDefaultModuleImpl, AutoRigService)