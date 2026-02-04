// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Internationalization/Culture.h"
#include "IWebBrowserWindow.h"
#include "Misc/AutomationTest.h"
#include "Misc/EngineVersion.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

#include "AIAssistantConfig.h"
#include "AIAssistantMessageUtils.h"
#include "AIAssistantTextMessage.h"
#include "AIAssistantToolResponse.h"
#include "AIAssistantWebApi.h"
#include "AIAssistantWebApplication.h"
#include "AIAssistantWebJavaScriptResultDelegate.h"
#include "Tests/AIAssistantFakeWebJavaScriptDelegateBinder.h"
#include "Tests/AIAssistantFakeWebJavaScriptExecutor.h"
#include "Tests/AIAssistantFakeWebApi.h"
#include "Tests/AIAssistantTestFlags.h"
#include "Tests/AIAssistantUefnModeConsoleVar.h"
#include "Tests/ToolsetRegistryFakeToolsetHandler.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::AIAssistant
{
	// Create a user message.
	static FAddMessageToConversationOptions CreateUserMessage()
	{
		FAddMessageToConversationOptions Options;
		auto& Message = Options.Message;
		Message.MessageRole = EMessageRole::User;
		auto& MessageContentItem = Message.MessageContent.Emplace_GetRef();
		MessageContentItem.bVisibleToUser = true;
		MessageContentItem.ContentType = EMessageContentType::Text;
		MessageContentItem.Content.Emplace<FTextMessageContent>();
		MessageContentItem.Content.Get<FTextMessageContent>().Text = TEXT("hello");
		return Options;
	}

	// Create a navigation request for opening a link in the main frame.
	static FWebNavigationRequest CreateWebNavigationRequestForLink()
	{
		FWebNavigationRequest Request;
		Request.bIsRedirect = false;
		Request.bIsMainFrame = true;
		Request.bIsExplicitTransition = false;
		Request.TransitionSource = EWebTransitionSource::Link;
		Request.TransitionSourceQualifier = EWebTransitionSourceQualifier::Unknown;
		return Request;
	}

	// Fake web API with a fake JavaScript execution environment.
	struct FFakeWebApiWithFakeJavaScriptEnvironment
	{
		FFakeWebApiWithFakeJavaScriptEnvironment() :
			WebApi(MakeShared<FFakeWebApi>(
				JavaScriptExecutor, JavaScriptDelegateBinder, UnbindDelegate))
		{
		}

		FFakeWebJavaScriptExecutor JavaScriptExecutor;
		FFakeWebJavaScriptDelegateBinder JavaScriptDelegateBinder;
		FSimpleMulticastDelegate UnbindDelegate;
		TSharedPtr<FFakeWebApi> WebApi;
	};

	// Factory that tracks created FWebApi instances.
	struct FFakeWebApiTracker
	{
		TArray<TSharedPtr<FFakeWebApiWithFakeJavaScriptEnvironment>> WebApis;

		TFunction<TSharedPtr<FWebApi>()> CreateFactory()
		{
			return [this]() -> TSharedPtr<FWebApi>
				{
					auto WebApiContainer = MakeShared<FFakeWebApiWithFakeJavaScriptEnvironment>();
					WebApis.Add(WebApiContainer);
					return WebApiContainer->WebApi;
				};
		}
	};

	// Creates a web application with a default configuration while tracking web API instances.
	template <typename FWebApplicationType>
	struct TWebApplicationWithTracker
	{
		TWebApplicationWithTracker(
			FAutomationTestBase& InTestBase, const FString& DevOptionsRawJson = FString()) :
			Config(FConfig::Load()),
			WebApplication(
				MakeShared<FWebApplicationType>(WebApiTracker.CreateFactory(), DevOptionsRawJson)),
			TestBase(InTestBase)
		{
		}

		// Navigate to the main URL.
		void NavigateToMainUrl()
		{
			WebApplication->OnBeforeNavigation(
				Config.MainUrl, CreateWebNavigationRequestForLink());
			WebApplication->OnPageLoadComplete();
			(void)TestBase.TestEqual(
				TEXT("NotLoaded"), WebApplication->GetLoadState(),
				FWebApplication::ELoadState::NotLoaded);
		}

		// Get the most recently created fake web API and report an error if one isn't found.
		TSharedPtr<FFakeWebApi> GetWebApi() const
		{
			TSharedPtr<FFakeWebApi> WebApi;
			int32 NumberOfWebApis = WebApiTracker.WebApis.Num();
			if (NumberOfWebApis > 0)
			{
				WebApi = WebApiTracker.WebApis[NumberOfWebApis - 1]->WebApi;
			}
			(void)TestBase.TestTrue(TEXT("HasWebApi"), WebApi ? true : false);
			return WebApi;
		}

		// Ensure IsInitialized() is called to make sure the web API is available.
		bool TestExpectIsInitialized()
		{
			auto FakeWebApi = GetWebApi();
			FWebApiBoolResult Result;
			Result.bValue = true;
			return FakeWebApi && FakeWebApi->TestExpectAsyncFunctionCallAndComplete(
				TestBase, TEXT(""), *FFakeWebApi::GetWebApiAvailableFunction(), TEXT(""),
				*Result.ToJson(false), false);
		}

		// Ensure the locale was updated and complete the execution.
		bool TestExpectUpdateGlobalLocale()
		{
			auto FakeWebApi = GetWebApi();
			return FakeWebApi && FakeWebApi->TestExpectAsyncFunctionCallAndComplete(
				TestBase, nullptr, TEXT("updateGlobalLocale"),
				*FString::Printf(
					TEXT("\"%s\""), *FInternationalization::Get().GetCurrentLanguage()->GetName()),
				TEXT(""), false);
		}

		// Ensure the agent environment was added returning a reference to the fake handle if an agent
		// environment was added.
		TUniquePtr<FAgentEnvironmentHandle> TestExpectAddAgentEnvironment(
			TOptional<bool> ExpectedUefnMode = TOptional<bool>())
		{
			auto AgentEnvironmentHandle = MakeUnique<FAgentEnvironmentHandle>();
			AgentEnvironmentHandle->Hash.Hash = TEXT("fake_hash");
			AgentEnvironmentHandle->Id.Id = TEXT("fake_id");
			auto FakeWebApi = GetWebApi();
			bool bExpectedUefnMode =
				ExpectedUefnMode.IsSet() ? ExpectedUefnMode.GetValue() : IsUefnMode();
			return FakeWebApi && FakeWebApi->TestExpectAsyncFunctionCallAndComplete(
				TestBase, nullptr, TEXT("addAgentEnvironment"),
				*WebApplication->GetAgentEnvironment(bExpectedUefnMode)->ToJson(false),
				*AgentEnvironmentHandle->ToJson(false), false)
				? MoveTemp(AgentEnvironmentHandle)
				: TUniquePtr<FAgentEnvironmentHandle>();
		}

		// Ensure an agent environment was set.
		bool TestExpectSetAgentEnvironment(const FAgentEnvironmentId& AgentEnvironmentId)
		{
			auto FakeWebApi = GetWebApi();
			return FakeWebApi && FakeWebApi->TestExpectAsyncFunctionCallAndComplete(
				TestBase, nullptr, TEXT("setAgentEnvironment"), *AgentEnvironmentId.ToJson(false),
				TEXT(""), false);
		}

		// Verify the application was initialized.
		bool TestInitialized()
		{
			bool bIsInitialized = 
				TestBase.TestEqual(TEXT("CreatedOneWebApi"), WebApiTracker.WebApis.Num(), 1);
			bIsInitialized = TestExpectIsInitialized() && bIsInitialized;
			bIsInitialized = TestExpectUpdateGlobalLocale() && bIsInitialized;
			bIsInitialized = TestBase.TestEqual(
				TEXT("StillNotLoaded"), WebApplication->GetLoadState(),
				FWebApplication::ELoadState::NotLoaded) && bIsInitialized;

			auto AgentEnvironmentHandle = TestExpectAddAgentEnvironment();
			bIsInitialized =
				AgentEnvironmentHandle.IsValid() &&
				TestExpectSetAgentEnvironment(AgentEnvironmentHandle->Id) &&
				bIsInitialized;
			bIsInitialized = TestBase.TestEqual(
				TEXT("Loaded"), WebApplication->GetLoadState(),
				FWebApplication::ELoadState::Complete) && bIsInitialized;
			return bIsInitialized;
		}

		// Ensure the application is initialized by navigating to the main URL and verifying
		// initializers have been called.
		bool EnsureInitialized()
		{
			NavigateToMainUrl();
			return TestInitialized();
		}

		// Verify that a conversation was created and complete the method.
		bool TestExpectCreateConversation()
		{
			auto WebApi = GetWebApi();
			return WebApi && WebApi->TestExpectAsyncFunctionCallAndComplete(
				TestBase, nullptr, TEXT("createConversation"), TEXT(""), TEXT("{}"), false);
		}

		// Expect a JSON error 
		static const TCHAR* ExpectJavaScriptError(FAutomationTestBase& TestBase)
		{
			static const TCHAR* ErrorJson = TEXT(R"json({"error": "fake error"})json");
			TestBase.AddExpectedMessage(
				ErrorJson, EAutomationExpectedMessageFlags::MatchType::Contains, 1, false);
			return ErrorJson;
		}

		FFakeWebApiTracker WebApiTracker;
		FConfig Config;
		TSharedPtr<FWebApplicationType> WebApplication;
		FAutomationTestBase& TestBase;
	};

	class FSpyWebApplication : public FWebApplication
	{
	public:
		FSpyWebApplication(
			TFunction<TSharedPtr<FWebApi>()> InWebApiFactory,
			const FString& DevOptionsRawJson = FString()) :
			FWebApplication(MoveTemp(InWebApiFactory), DevOptionsRawJson)
		{
		}

		virtual ~FSpyWebApplication() override = default;

		void SetRegistry(TSharedPtr<UE::ToolsetRegistry::FToolsetRegistry> InRegistry)
		{
			Registry = InRegistry;
		}

		virtual UE::ToolsetRegistry::FToolsetRegistry& GetToolsetRegistry() override
		{
			check(Registry);
			return *Registry;
		}

		using FWebApplication::OnConversationUpdate;

		void AddUserMessageToConversation(
			FAddMessageToConversationOptions&& Options) override {
			AddUserMessageToConversationCalls.Add(Options);
			if (bCallBaseAddUserMessageToConversation)
			{
				FWebApplication::AddUserMessageToConversation(MoveTemp(Options));
			}
		}

		void ProcessMessage(const FMessage& Message) override
		{
			ProcessMessageCalls.Add(Message);
			if (bCallBaseProcessMessage)
			{
				FWebApplication::ProcessMessage(Message);
			}
		}

		TFuture<TValueOrError<void, FString>> ProcessToolCallContent(
			const FToolCallContent& ToolCall) override
		{
			ProcessToolCallContentCalls.Add(ToolCall);
			if (bCallBaseProcessToolCallContent || ProcessToolCallContentFakeResults.IsEmpty())
			{
				return FWebApplication::ProcessToolCallContent(ToolCall);
			}
			TSharedPtr<TPromise<TValueOrError<void, FString>>> ResultPromise;
			bool Successful = ProcessToolCallContentFakeResults.Dequeue(ResultPromise);
			check(Successful);
			return ResultPromise->GetFuture();
		}

		TSharedPtr<UE::ToolsetRegistry::FToolsetRegistry> Registry;

		bool bCallBaseAddUserMessageToConversation = true;
		TArray<FAddMessageToConversationOptions> AddUserMessageToConversationCalls;

		bool bCallBaseProcessMessage = true;
		TArray<FMessage> ProcessMessageCalls;

		bool bCallBaseProcessToolCallContent = true;
		TArray<FToolCallContent> ProcessToolCallContentCalls;
		TQueue<TSharedPtr<TPromise<TValueOrError<void, FString>>>>
			ProcessToolCallContentFakeResults;
	};

	using FWebApplicationWithTracker = TWebApplicationWithTracker<FWebApplication>;
	using FSpyWebApplicationWithTracker = TWebApplicationWithTracker<FSpyWebApplication>;

	BEGIN_DEFINE_SPEC(
		FAIAssistantWebApplicationTestCreateWebApiFactory,
		"AI.Assistant.WebApplication.CreateWebApiFactory",
		AIAssistantTest::Flags)
	END_DEFINE_SPEC(FAIAssistantWebApplicationTestCreateWebApiFactory)

	void FAIAssistantWebApplicationTestCreateWebApiFactory::Define()
	{
		It(TEXT("should create a WebApi"), [this]
			{
				FFakeWebJavaScriptExecutor JavaScriptExecutor;
				FFakeWebJavaScriptDelegateBinder JavaScriptDelegateBinder;
				FSimpleMulticastDelegate UnbindDelegate;
				auto Factory = FWebApplication::CreateWebApiFactory(
					JavaScriptExecutor, JavaScriptDelegateBinder, UnbindDelegate);
				if (!TestTrue(TEXT("FactoryIsSet"), Factory.IsSet())) return;

				auto WebApi = Factory();
				if (!TestTrue(TEXT("FactoryCreatedWebApi"), WebApi.IsValid())) return;

				// Ensure the web API is bound to the JavaScript environment.
				(void)TestEqual(
					TEXT("BoundApiToJavaScriptEnvironment"),
					JavaScriptDelegateBinder.BoundObjects.Num(), 1);
				// Make sure the web API is using the supplied executor.
				WebApi->UpdateGlobalLocale(TEXT("us-en"));
				(void)TestNotEqual(
					TEXT("ExecutedFunction"), JavaScriptExecutor.ExecutedJavaScriptText.Num(), 0);
			});

		It(TEXT("should create a unique WebApi"), [this]
			{
				FFakeWebJavaScriptExecutor JavaScriptExecutor;
				FFakeWebJavaScriptDelegateBinder JavaScriptDelegateBinder;
				FSimpleMulticastDelegate UnbindDelegate;
				auto Factory = FWebApplication::CreateWebApiFactory(
					JavaScriptExecutor, JavaScriptDelegateBinder, UnbindDelegate);
				if (!TestTrue(TEXT("FactoryIsSet"), Factory.IsSet())) return;

				auto WebApi = Factory();
				(void)TestTrue(TEXT("FactoryCreatedWebApi"), WebApi.IsValid());

				auto AnotherWebApi = Factory();
				(void)TestTrue(TEXT("FactoryCreatedNewWebApi"), AnotherWebApi.IsValid());
				(void)TestNotEqual(TEXT("FactoryCreatesNewWebApis"), WebApi, AnotherWebApi);
			});

		It(TEXT("should create a WebApi with callbacks that can be canceled"), [this]
			{
				FFakeWebJavaScriptExecutor JavaScriptExecutor;
				FFakeWebJavaScriptDelegateBinder JavaScriptDelegateBinder;
				FSimpleMulticastDelegate UnbindDelegate;
				auto Factory = FWebApplication::CreateWebApiFactory(
					JavaScriptExecutor, JavaScriptDelegateBinder, UnbindDelegate);
				if (!TestTrue(TEXT("FactoryIsSet"), Factory.IsSet())) return;

				auto WebApi = Factory();
				if (!TestTrue(TEXT("FactoryCreatedWebApi"), WebApi.IsValid())) return;

				auto Result = WebApi->CreateConversation();
				UnbindDelegate.Broadcast();

				auto NothingOrError = Result.Consume();
				if (!TestTrue(TEXT("HasError"), NothingOrError.HasError())) return;
				(void)TestEqual(
					TEXT("Canceled"), NothingOrError.GetError(),
					UAIAssistantWebJavaScriptResultDelegate::CanceledError);
			});
	}

	BEGIN_DEFINE_SPEC(
		FAIAssistantWebApplicationTestGetAgentEnvironment,
		"AI.Assistant.WebApplication.GetAgentEnvironment",
		AIAssistantTest::Flags)
	END_DEFINE_SPEC(FAIAssistantWebApplicationTestGetAgentEnvironment)

	void FAIAssistantWebApplicationTestGetAgentEnvironment::Define()
	{
		It(TEXT("should return UEFN environment name when bUseUefnMode is true"), [this]
			{
				FWebApplicationWithTracker WebApplicationWithTracker(*this);
				auto WebApplication = WebApplicationWithTracker.WebApplication;
				auto AgentEnvironment = WebApplication->GetAgentEnvironment(true);
				(void)TestEqual(
					TEXT("EnvironmentName"),
					AgentEnvironment->Descriptor.EnvironmentName, TEXT("UEFN"));
				(void)TestEqual(
					TEXT("EnvironmentVersion"),
					AgentEnvironment->Descriptor.EnvironmentVersion,
					FEngineVersion::Current().ToString());
			});

		It(TEXT("should return UE environment name when bUseUefnMode is false"), [this]
			{
				FWebApplicationWithTracker WebApplicationWithTracker(*this);
				auto WebApplication = WebApplicationWithTracker.WebApplication;
				auto AgentEnvironment = WebApplication->GetAgentEnvironment(false);
				(void)TestEqual(
					TEXT("EnvironmentName"),
					AgentEnvironment->Descriptor.EnvironmentName, TEXT("UE"));
				(void)TestEqual(
					TEXT("EnvironmentVersion"),
					AgentEnvironment->Descriptor.EnvironmentVersion,
					FEngineVersion::Current().ToString());
			});

		It(TEXT("should handle devOptions"), [this]
			{
				// Create web application with devOptions.
				FString DevOptionsRawJson =
					TEXT(R"json({"testOption":"testValue","anotherOption":42})json");
				FFakeWebApiTracker WebApiTracker;
				auto WebApplication = MakeShared<FWebApplication>(
					WebApiTracker.CreateFactory(),
					DevOptionsRawJson);

				// Verify the agent environment.
				auto AgentEnvironment = WebApplication->GetAgentEnvironment(false);
				(void)TestEqual(
					TEXT("EnvironmentName"),
					AgentEnvironment->Descriptor.EnvironmentName, TEXT("UE"));
				(void)TestEqual(
					TEXT("EnvironmentVersion"),
					AgentEnvironment->Descriptor.EnvironmentVersion,
					FEngineVersion::Current().ToString());
				(void)TestEqual(
					TEXT("DevOptions"),
					AgentEnvironment->Descriptor.DevOptionsRawJson,
					DevOptionsRawJson);
			});
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestCreateUserMessageNoHiddenContext,
		"AI.Assistant.WebApplication.CreateUserMessageNoHiddenContext",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestCreateUserMessageNoHiddenContext::RunTest(
		const FString& UnusedParameters)
	{
		const TCHAR* VisibleMessage = TEXT("hello");
		auto MessageOptions = CreateUserMessage(VisibleMessage, TEXT(""));
		(void)TestFalse(TEXT("ConversationId"), MessageOptions.ConversationId.IsSet());
		auto& Message = MessageOptions.Message;
		(void)TestEqual(TEXT("MessageRole"), Message.MessageRole, EMessageRole::User);
		if (!TestEqual(TEXT("MessageContentNum"), Message.MessageContent.Num(), 1)) return false;

		auto& MessageContent = Message.MessageContent[0];
		if (!(TestEqual(TEXT("ContentType"), MessageContent.ContentType,
				EMessageContentType::Text) &&
			TestTrue(TEXT("VisibleToUser"), MessageContent.bVisibleToUser)))
		{
			return false;
		}
		auto& TextMessageContent = MessageContent.Content.Get<FTextMessageContent>();
		(void)TestEqual(TEXT("VisibleText"), TextMessageContent.Text, VisibleMessage);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestCreateUserMessageHiddenContext,
		"AI.Assistant.WebApplication.CreateUserMessageHiddenContext",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestCreateUserMessageHiddenContext::RunTest(
		const FString& UnusedParameters)
	{
		const TCHAR* VisibleMessage = TEXT("hello");
		const TCHAR* HiddenContext = TEXT("hidden context");
		auto MessageOptions = CreateUserMessage(VisibleMessage, HiddenContext);
		(void)TestFalse(TEXT("ConversationId"), MessageOptions.ConversationId.IsSet());
		auto& Message = MessageOptions.Message;
		(void)TestEqual(TEXT("MessageRole"), Message.MessageRole, EMessageRole::User);
		if (!TestEqual(TEXT("MessageContentNum"), Message.MessageContent.Num(), 2)) return false;

		auto& VisibleMessageContent = Message.MessageContent[0];
		auto& HiddenMessageContent = Message.MessageContent[1];
		if (!(
			TestEqual(
				TEXT("VisibleContentType"), VisibleMessageContent.ContentType,
				EMessageContentType::Text) &&
			TestTrue(TEXT("VisibleContentVisibleToUser"), VisibleMessageContent.bVisibleToUser) &&
			TestEqual(
				TEXT("HiddenContentType"), HiddenMessageContent.ContentType,
				EMessageContentType::Text) &&
			TestFalse(TEXT("HiddenContentVisibleToUser"), HiddenMessageContent.bVisibleToUser)))
		{
			return false;
		}
		auto& VisibleTextMessageContent = VisibleMessageContent.Content.Get<FTextMessageContent>();
		(void)TestEqual(TEXT("VisibleText"), VisibleTextMessageContent.Text, VisibleMessage);
	
		auto& HiddenTextMessageContent = HiddenMessageContent.Content.Get<FTextMessageContent>();
		(void)TestEqual(TEXT("HiddenText"), HiddenTextMessageContent.Text, HiddenContext);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestConstruct,
		"AI.Assistant.WebApplication.Construct",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestConstruct::RunTest(const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		(void)TestEqual(
			TEXT("LoadState"),
			WebApplication->GetLoadState(),
			FWebApplication::ELoadState::NotLoaded);
		return TestEqual(
			TEXT("NoWebApis"),
			WebApplicationWithTracker.WebApiTracker.WebApis.Num(),
			0);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestOnBeforeNavigation,
		"AI.Assistant.WebApplication.OnBeforeNavigation",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestOnBeforeNavigation::RunTest(const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		WebApplication->OnBeforeNavigation(
			WebApplicationWithTracker.Config.MainUrl, CreateWebNavigationRequestForLink());
		(void)TestEqual(
			TEXT("StillLoading"), WebApplication->GetLoadState(),
			FWebApplication::ELoadState::NotLoaded);
	
		WebApplication->OnBeforeNavigation(
			TEXT("https://not.assistant.url"), CreateWebNavigationRequestForLink());
		(void)TestEqual(
			TEXT("StillLoading"), WebApplication->GetLoadState(),
			FWebApplication::ELoadState::NotLoaded);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestOnPageLoadError,
		"AI.Assistant.WebApplication.OnPageLoadError",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestOnPageLoadError::RunTest(const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		(void)WebApplication->OnBeforeNavigation(
			WebApplicationWithTracker.Config.MainUrl, CreateWebNavigationRequestForLink());
		WebApplication->OnPageLoadError();
		(void)TestEqual(
			TEXT("ErrorOccurred"), WebApplication->GetLoadState(),
			FWebApplication::ELoadState::Error);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestPageLoadNonMainPage,
		"AI.Assistant.WebApplication.PageLoadNonMainPage",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestPageLoadNonMainPage::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		const TCHAR* NonAssistantPage = TEXT("https://unrealengine.com");
		(void)WebApplication->OnBeforeNavigation(
			NonAssistantPage, CreateWebNavigationRequestForLink());
		WebApplication->OnPageLoadComplete();
		(void)TestEqual(
			TEXT("NotLoaded"), WebApplication->GetLoadState(),
			FWebApplication::ELoadState::NotLoaded);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestPageLoadMainPage,
		"AI.Assistant.WebApplication.PageLoadMainPage",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestPageLoadMainPage::RunTest(const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		return WebApplicationWithTracker.EnsureInitialized();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestPageLoadMainPageIsInitializedFails,
		"AI.Assistant.WebApplication.PageLoadMainPageIsInitializedFails",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestPageLoadMainPageIsInitializedFails::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		WebApplicationWithTracker.NavigateToMainUrl();

		auto FakeWebApi = WebApplicationWithTracker.GetWebApi();
		if (!FakeWebApi) return false;

		FWebApiBoolResult Result;
		(void)FakeWebApi->TestExpectAsyncFunctionCallAndComplete(
			*this, TEXT(""), *FFakeWebApi::GetWebApiAvailableFunction(),
			TEXT(""), *Result.ToJson(false), false);

		(void)TestEqual(
			TEXT("NotLoaded"), WebApplication->GetLoadState(),
			FWebApplication::ELoadState::NotLoaded);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestPageLoadMainPageIsInitializedFailsWithError,
		"AI.Assistant.WebApplication.PageLoadMainPageIsInitializedFailsWithError",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestPageLoadMainPageIsInitializedFailsWithError::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		WebApplicationWithTracker.NavigateToMainUrl();

		const TCHAR* ErrorJson = FWebApplicationWithTracker::ExpectJavaScriptError(*this);
		auto FakeWebApi = WebApplicationWithTracker.GetWebApi();
		if (!FakeWebApi) return false;

		(void)FakeWebApi->TestExpectAsyncFunctionCallAndComplete(
			*this, TEXT(""), *FFakeWebApi::GetWebApiAvailableFunction(),
			TEXT(""), ErrorJson, true);

		(void)TestEqual(
			TEXT("FailedToLoad"), WebApplication->GetLoadState(),
			FWebApplication::ELoadState::Error);

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestPageLoadMainPageUpdateEnvironmentFails,
		"AI.Assistant.WebApplication.PageLoadMainPageUpdateEnvironmentFails",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestPageLoadMainPageUpdateEnvironmentFails::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		WebApplicationWithTracker.NavigateToMainUrl();

		(void)WebApplicationWithTracker.TestExpectIsInitialized();
		(void)WebApplicationWithTracker.TestExpectUpdateGlobalLocale();

		const TCHAR* ErrorJson = FWebApplicationWithTracker::ExpectJavaScriptError(*this);
		auto FakeWebApi = WebApplicationWithTracker.GetWebApi();
		if (!FakeWebApi) return false;
	
		(void)FakeWebApi->TestExpectAsyncFunctionCallAndComplete(
			*this, nullptr, TEXT("addAgentEnvironment"),
			*WebApplication->GetAgentEnvironment(IsUefnMode())->ToJson(false),
			ErrorJson, true);

		(void)TestEqual(
			TEXT("SetAgentEnvironmentNotCalled"),
			FakeWebApi->FindExecutedAsyncFunctions(nullptr, TEXT("setAgentEnvironment")).Num(), 0);

		(void)TestEqual(
			TEXT("FailedToLoad"), WebApplication->GetLoadState(),
			FWebApplication::ELoadState::Error);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestChangeUefnMode,
		"AI.Assistant.WebApplication.ChangeUefnMode",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestChangeUefnMode::RunTest(const FString& UnusedParameters)
	{
		auto UefnModeConsoleVariableRestorer = MakeShared<ScopedUefnModeConsoleVariableRestorer>();
		auto WebApplicationWithTracker = MakeShared<FWebApplicationWithTracker>(*this);
		if (!WebApplicationWithTracker->EnsureInitialized()) return false;

		// Clear executed functions.
		auto FakeWebApi = WebApplicationWithTracker->GetWebApi();
		if (!FakeWebApi) return false;
		FakeWebApi->ExecutedAsyncFunctions.Empty();

		// Change UEFN mode.
		bool bExpectedUefnMode = !IsUefnMode();
		auto* UefnModeVariable = FindUefnModeConsoleVariable();
		if (!TestTrue(TEXT("UEFNVar"), UefnModeVariable ? true : false)) return false;
		UefnModeVariable->Set(bExpectedUefnMode);

		// Wait for UEFN mode to change and make sure that it was updated.
		AddCommand(
			new FDelayedFunctionLatentCommand(
				[this, UefnModeConsoleVariableRestorer, WebApplicationWithTracker,
				bExpectedUefnMode]
				{
					auto AgentEnvironmentHandle =
						WebApplicationWithTracker->TestExpectAddAgentEnvironment(
							TOptional<bool>(bExpectedUefnMode));
					return AgentEnvironmentHandle.IsValid() &&
						WebApplicationWithTracker->TestExpectSetAgentEnvironment(
							AgentEnvironmentHandle->Id) &&
						TestEqual(
							TEXT("Loaded"),
							WebApplicationWithTracker->WebApplication->GetLoadState(),
							FWebApplication::ELoadState::Complete);
				},
				ConsoleVariableUpdateDelayInSeconds));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestCultureChanged,
		"AI.Assistant.WebApplication.CultureChanged",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestCultureChanged::RunTest(const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		auto WebApi = WebApplicationWithTracker.GetWebApi();
		if (!WebApi) return false;
		WebApi->ExecutedAsyncFunctions.Empty();

		FInternationalization::Get().OnCultureChanged().Broadcast();
		return WebApplicationWithTracker.TestExpectUpdateGlobalLocale();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestCreateConversationNotLoaded,
		"AI.Assistant.WebApplication.CreateConversationNotLoaded",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestCreateConversationNotLoaded::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		// If the application isn't loaded, creating a conversation should do nothing.
		WebApplication->CreateConversation();

		(void)TestEqual(
			TEXT("NoWebApis"), WebApplicationWithTracker.WebApiTracker.WebApis.Num(), 0);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestCreateConversationSuccessful,
		"AI.Assistant.WebApplication.CreateConversationSuccessful",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestCreateConversationSuccessful::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		WebApplication->CreateConversation();
		auto WebApi = WebApplicationWithTracker.GetWebApi();
		if (!WebApi) return false;

		(void)WebApplicationWithTracker.TestExpectCreateConversation();
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestCreateConversationFailure,
		"AI.Assistant.WebApplication.CreateConversationFailure",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestCreateConversationFailure::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		WebApplication->CreateConversation();
		auto WebApi = WebApplicationWithTracker.GetWebApi();
		if (!WebApi) return false;

		const TCHAR* ErrorJson = FWebApplicationWithTracker::ExpectJavaScriptError(*this);
		(void)WebApi->TestExpectAsyncFunctionCallAndComplete(
			*this, nullptr, TEXT("createConversation"), TEXT(""), ErrorJson, true);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationOnConversationUpdateProcessMessages,
		"AI.Assistant.WebApplication.OnConversationUpdate.ProcessMessages",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationOnConversationUpdateProcessMessages::RunTest(
		const FString& UnusedParameters)
	{
		auto Registry = MakeShared<UE::ToolsetRegistry::FToolsetRegistry>();
		FSpyWebApplicationWithTracker WebApplicationWithTracker(*this);
		WebApplicationWithTracker.WebApplication->SetRegistry(Registry);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		auto WebApi = WebApplicationWithTracker.GetWebApi();
		if (!WebApi) return false;

		// Set up Conversation.
		FConversationId Id;
		Id.Id = TEXT("conversation1");

		FConversation Conversation;
		Conversation.Messages.Add(MakeAgentTextMessage(0, TEXT("How are you today?")));
		Conversation.Messages.Add(MakeUserTextMessage(TEXT("I'm fine, and you?")));

		// Trigger OnConversationUpdate and ensure that the correct messages are sent down.
		auto Future = WebApplication->OnConversationUpdate(Id);
		(void)WebApi->TestExpectAsyncFunctionCallAndComplete(
			*this, nullptr, TEXT("getConversation"), *Id.ToJson(false),
			*Conversation.ToJson(false), false);

		if (TestTrue(TEXT("OnConversationUpdate_Success"), Future.Get().HasValue())
			&& TestEqual(
				TEXT("OnConversationUpdate_CallCount"),
				WebApplication->ProcessMessageCalls.Num(), 2))
		{
			(void)TestEqual(
				TEXT("OnConversationUpdate_Message0"),
				WebApplication->ProcessMessageCalls[0].ToJson(true),
				Conversation.Messages[0].ToJson(true));
			(void)TestEqual(
				TEXT("OnConversationUpdate_Message1"),
				WebApplication->ProcessMessageCalls[1].ToJson(true),
				Conversation.Messages[1].ToJson(true));
		}
	
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationProcessMessageTextContentMessage,
		"AI.Assistant.WebApplication.ProcessMessage.TextContentMessage",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationProcessMessageTextContentMessage::RunTest(
		const FString& UnusedParameters)
	{
		auto Registry = MakeShared<UE::ToolsetRegistry::FToolsetRegistry>();
		FSpyWebApplicationWithTracker WebApplicationWithTracker(*this);
		WebApplicationWithTracker.WebApplication->SetRegistry(Registry);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		WebApplication->ProcessMessage(MakeAgentTextMessage(0, TEXT("How are you today?")));
		WebApplication->ProcessMessage(MakeUserTextMessage(TEXT("I'm fine, and you?")));

		// No tool calls should be made for text content messages.
		TestTrue(TEXT("ProcessMessageTextContentMessage"),
			WebApplication->ProcessToolCallContentCalls.IsEmpty());

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationProcessMessageToolCallMessage,
		"AI.Assistant.WebApplication.ProcessMessage.ToolCallMessage",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationProcessMessageToolCallMessage::RunTest(
		const FString& UnusedParameters)
	{
		auto Registry = MakeShared<UE::ToolsetRegistry::FToolsetRegistry>();
		FSpyWebApplicationWithTracker WebApplicationWithTracker(*this);
		WebApplicationWithTracker.WebApplication->SetRegistry(Registry);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		FToolCallContent PeanutButter = MakeToolCallContent(
			TEXT("Sandwich.SpreadPeanutButter"),
			TEXT(R"json({"type": "crunchy"})json"),
			MakeTuple(1, 1));
		FToolCallContent Jelly = MakeToolCallContent(
			TEXT("Sandwich.SpreadJelly"),
			TEXT(R"json({"flavor": "strawberry"})json"),
			MakeTuple(1, 2));

		FMessage AgentToolCallMessage = MakeAgentToolCallMessage(1, { PeanutButter, Jelly });

		WebApplication->bCallBaseProcessToolCallContent = false;
		WebApplication->ProcessToolCallContentFakeResults.Enqueue(
			MakeShared<TPromise<TValueOrError<void, FString>>>(
				MakeFulfilledPromise<TValueOrError<void, FString>>(MakeValue())));
		WebApplication->ProcessToolCallContentFakeResults.Enqueue(
			MakeShared<TPromise<TValueOrError<void, FString>>>(
				MakeFulfilledPromise<TValueOrError<void, FString>>(MakeValue())));
		WebApplication->ProcessMessage(AgentToolCallMessage);

		// Check that each tool call was processed.
		if (TestEqual(
			TEXT("ProcessMessageWithToolCalls_ProcessToolCallContentCount"),
			WebApplication->ProcessToolCallContentCalls.Num(), 2))
		{
			(void)TestEqual(
				TEXT("ProcessMessageWithToolCalls_ProcessToolCallContentCount"),
				WebApplication->ProcessToolCallContentCalls[0].ToJson(true),
				PeanutButter.ToJson(true));
			(void)TestEqual(
				TEXT("ProcessMessageWithToolCalls_ProcessToolCallContentCount"),
				WebApplication->ProcessToolCallContentCalls[1].ToJson(true),
				Jelly.ToJson(true));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationProcessMessageOnlyProcessRequiredToolCalls,
		"AI.Assistant.WebApplication.ProcessMessage.OnlyProcessRequiredToolCalls",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationProcessMessageOnlyProcessRequiredToolCalls::RunTest(
		const FString& UnusedParameters)
	{
		auto Registry = MakeShared<UE::ToolsetRegistry::FToolsetRegistry>();
		FSpyWebApplicationWithTracker WebApplicationWithTracker(*this);
		WebApplicationWithTracker.WebApplication->SetRegistry(Registry);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		FToolCallContent PeanutButter = MakeToolCallContent(
			TEXT("Sandwich.SpreadPeanutButter"),
			TEXT(R"json({"type": "crunchy"})json"),
			MakeTuple(1, 1));
		FToolCallContent Jelly = MakeToolCallContent(
			TEXT("Sandwich.SpreadJelly"),
			TEXT(R"json({"flavor": "strawberry"})json"),
			MakeTuple(1, 2));
		Jelly.ResponseRequired = false;

		FMessage AgentToolCallMessage = MakeAgentToolCallMessage(1, { PeanutButter, Jelly });

		WebApplication->bCallBaseProcessToolCallContent = false;
		WebApplication->ProcessToolCallContentFakeResults.Enqueue(
			MakeShared<TPromise<TValueOrError<void, FString>>>(
				MakeFulfilledPromise<TValueOrError<void, FString>>(MakeValue())));
		WebApplication->ProcessToolCallContentFakeResults.Enqueue(
			MakeShared<TPromise<TValueOrError<void, FString>>>(
				MakeFulfilledPromise<TValueOrError<void, FString>>(MakeValue())));
		WebApplication->ProcessMessage(AgentToolCallMessage);

		// Check that the tool that did not require a response was not processed.
		if (TestEqual(
			TEXT("ProcessMessageWithToolCalls_ProcessToolCallContentCount"),
			WebApplication->ProcessToolCallContentCalls.Num(), 1))
		{
			(void)TestEqual(
				TEXT("ProcessMessageWithToolCalls_ProcessToolCallContentCount"),
				WebApplication->ProcessToolCallContentCalls[0].ToJson(true),
				PeanutButter.ToJson(true));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationProcessMessageProcessOnlyOnce,
		"AI.Assistant.WebApplication.ProcessMessage.ProcessOnlyOnce",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationProcessMessageProcessOnlyOnce::RunTest(
		const FString& UnusedParameters)
	{
		auto Registry = MakeShared<UE::ToolsetRegistry::FToolsetRegistry>();
		FSpyWebApplicationWithTracker WebApplicationWithTracker(*this);
		WebApplicationWithTracker.WebApplication->SetRegistry(Registry);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		// Message with tool call and valid ID.
		FToolCallContent PeanutButter = MakeToolCallContent(
			TEXT("Sandwich.SpreadPeanutButter"),
			TEXT(R"json({"type": "crunchy"})json"),
			MakeTuple(1, 1));
		FMessage AgentToolCallMessage = MakeAgentToolCallMessage(1, { PeanutButter });

		// Set up fake ProcessToolCallContent result.
		WebApplication->bCallBaseProcessToolCallContent = false;
		WebApplication->ProcessToolCallContentFakeResults.Enqueue(
			MakeShared<TPromise<TValueOrError<void, FString>>>(
				MakeFulfilledPromise<TValueOrError<void, FString>>(MakeValue())));

		// First call should process.
		WebApplication->ProcessMessage(AgentToolCallMessage);
		(void)TestEqual(
			TEXT("First ProcessMessage should call ProcessToolCallContent once"),
			WebApplication->ProcessToolCallContentCalls.Num(), 1);

		// Second call with same ID should be ignored.
		WebApplication->ProcessMessage(AgentToolCallMessage);
		if (TestEqual(
			TEXT("Second ProcessMessage with duplicate MessageId should be ignored"),
			WebApplication->ProcessToolCallContentCalls.Num(), 1))
		{
			(void)TestEqual(
				TEXT("ProcessToolCallContent should be passed the SpreadPeanutButter tool"),
				WebApplication->ProcessToolCallContentCalls[0].ToJson(true),
				PeanutButter.ToJson(true));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationProcessMessageExitGracefullyOnError,
		"AI.Assistant.WebApplication.ProcessMessage.ExitGracefullyOnError",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationProcessMessageExitGracefullyOnError::RunTest(
		const FString& UnusedParameters)
	{
		auto Registry = MakeShared<UE::ToolsetRegistry::FToolsetRegistry>();
		FSpyWebApplicationWithTracker WebApplicationWithTracker(*this);
		WebApplicationWithTracker.WebApplication->SetRegistry(Registry);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		// Messages with tool calls and valid IDs.
		FToolCallContent PeanutButter = MakeToolCallContent(
			TEXT("Sandwich.SpreadPeanutButter"),
			TEXT(R"json({"type": "crunchy"})json"),
			MakeTuple(1, 1));
		FToolCallContent Jelly = MakeToolCallContent(
			TEXT("Sandwich.SpreadJelly"),
			TEXT(R"json({"flavor": "strawberry"})json"),
			MakeTuple(1, 2));
		FMessage AgentToolCallMessage = MakeAgentToolCallMessage(1, { PeanutButter, Jelly });

		// Set up fake ProcessToolCallContent result, but leave the promise unfulfilled.
		auto PeanutButterPromise = MakeShared<TPromise<TValueOrError<void, FString>>>();
		WebApplication->bCallBaseProcessToolCallContent = false;
		WebApplication->ProcessToolCallContentFakeResults.Enqueue(PeanutButterPromise);

		// Process tool call and wait for it to complete.
		WebApplication->ProcessMessage(AgentToolCallMessage);

		AddExpectedError(
			TEXT("Error processing tool call for message Message1: Peanut butter exploded"),
			EAutomationExpectedErrorFlags::Contains);

		// Fulfill the promise after the WebApplication has been shut down.
		PeanutButterPromise->SetValue(MakeError(TEXT("Peanut butter exploded")));

		if (TestEqual(
			TEXT("ProcessToolCallContent should only be called for the first message"),
			WebApplication->ProcessToolCallContentCalls.Num(), 1))
		{
			(void)TestEqual(
				TEXT("ProcessMessageWithToolCalls_ProcessToolCallContentCount"),
				WebApplication->ProcessToolCallContentCalls[0].ToJson(true),
				PeanutButter.ToJson(true));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationProcessMessageExitGracefullyOnShutdown,
		"AI.Assistant.WebApplication.ProcessMessage.ExitGracefullyOnShutdown",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationProcessMessageExitGracefullyOnShutdown::RunTest(
		const FString& UnusedParameters)
	{
		auto Registry = MakeShared<UE::ToolsetRegistry::FToolsetRegistry>();
		FSpyWebApplicationWithTracker WebApplicationWithTracker(*this);
		WebApplicationWithTracker.WebApplication->SetRegistry(Registry);
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		// Messages with tool calls and valid IDs.
		FToolCallContent PeanutButter = MakeToolCallContent(
			TEXT("Sandwich.SpreadPeanutButter"),
			TEXT(R"json({"type": "crunchy"})json"),
			MakeTuple(1, 1));
		FMessage AgentToolCallMessage = MakeAgentToolCallMessage(1, { PeanutButter });

		// Set up fake ProcessToolCallContent result.
		auto PeanutButterPromise = MakeShared<TPromise<TValueOrError<void, FString>>>();
		WebApplicationWithTracker.WebApplication->bCallBaseProcessToolCallContent = false;
		WebApplicationWithTracker.WebApplication->ProcessToolCallContentFakeResults.Enqueue(
			PeanutButterPromise);

		// Process tool call and wait for it to complete.
		WebApplicationWithTracker.WebApplication->ProcessMessage(AgentToolCallMessage);

		// Fulfill the promise after the WebApplication has been shut down.
		WebApplicationWithTracker.WebApplication.Reset();
		PeanutButterPromise->SetValue(MakeValue());

		// Since the object has already been torn down at this point, the best we can do is verify
		// that the engine does not crash.

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationProcessToolCallContentSuccessfulCall,
		"AI.Assistant.WebApplication.ProcessToolCallContent.SuccessfulCall",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationProcessToolCallContentSuccessfulCall::RunTest(
		const FString& UnusedParameters)
	{
		auto Registry = MakeShared<UE::ToolsetRegistry::FToolsetRegistry>();
		FSpyWebApplicationWithTracker WebApplicationWithTracker(*this);
		WebApplicationWithTracker.WebApplication->SetRegistry(Registry);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		// Messages with tool calls and valid IDs.
		FToolCallContent PeanutButter = MakeToolCallContent(
			TEXT("Sandwich.SpreadPeanutButter"),
			TEXT(R"json({"type": "crunchy"})json"),
			MakeTuple(1, 1));

		// Set up dummy toolset.
		auto SandwichToolset = MakeShared<UE::ToolsetRegistry::FFakeToolset>("Sandwich");
		auto PeanutButterToolCall = SandwichToolset->AddFakeToolCall(TEXT("SpreadPeanutButter"));
		Registry->RegisterToolset(SandwichToolset);
		WebApplication->bCallBaseAddUserMessageToConversation = false;

		// Process tool call and fulfill the promise successfully.
		WebApplication->ProcessToolCallContent(PeanutButter);
		PeanutButterToolCall->SetValue(
			MakeValue(UE::ToolsetRegistry::FFakeToolset::SUCCESSFUL_RESULT));

		// Expected response.
		FString ToolCallId = MakeToolCallId(1, 1);
		TValueOrError<FString, FString> ToolResult =
			MakeValue(UE::ToolsetRegistry::FFakeToolset::SUCCESSFUL_RESULT);
		auto ExpectedResponse = CreateToolResponseMessage(
			PeanutButter.Name, ToolCallId, ToolResult);

		if (TestEqual(
			TEXT("ProcessToolCallContent should be called once"),
			WebApplication->AddUserMessageToConversationCalls.Num(), 1))
		{
			TestEqual(
				TEXT("ProcessToolCallContent should add the expected message to the conversation"),
				WebApplication->AddUserMessageToConversationCalls[0].ToJson(true),
				ExpectedResponse.ToJson(true));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationProcessToolCallContentErroneousCall,
		"AI.Assistant.WebApplication.ProcessToolCallContent.ErroneousCall",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationProcessToolCallContentErroneousCall::RunTest(
		const FString& UnusedParameters)
	{
		auto Registry = MakeShared<UE::ToolsetRegistry::FToolsetRegistry>();
		FSpyWebApplicationWithTracker WebApplicationWithTracker(*this);
		WebApplicationWithTracker.WebApplication->SetRegistry(Registry);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		// Messages with tool calls and valid IDs.
		FToolCallContent PeanutButter = MakeToolCallContent(
			TEXT("Sandwich.SpreadPeanutButter"),
			TEXT(R"json({"type": "crunchy"})json"),
			MakeTuple(1, 1));

		// Set up dummy toolset.
		auto SandwichToolset = MakeShared<UE::ToolsetRegistry::FFakeToolset>("Sandwich");
		auto PeanutButterToolCallPromise =
			SandwichToolset->AddFakeToolCall(TEXT("SpreadPeanutButter"));
		Registry->RegisterToolset(SandwichToolset);

		// Process tool call and wait for it to complete.
		WebApplication->bCallBaseAddUserMessageToConversation = false;
		WebApplication->ProcessToolCallContent(PeanutButter);

		// Fulfill the promise with error value.
		FString ToolErrorJsonString = R"json({ "error": "Sandwich caught fire, somehow" })json";
		PeanutButterToolCallPromise->SetValue(MakeError(ToolErrorJsonString));

		// Verify that an error response was produced.
		FString ToolCallId = MakeToolCallId(1, 1);
		TValueOrError<FString, FString> ToolResult = MakeError(ToolErrorJsonString);
		auto ExpectedResponse = CreateToolResponseMessage(PeanutButter.Name, ToolCallId, ToolResult);
		if (TestEqual(
			TEXT("ProcessToolCallContent should not be called after shutdown"),
			WebApplication->AddUserMessageToConversationCalls.Num(), 1))
		{
			(void)TestEqual(
				TEXT("ProcessToolCallContent should not be called after shutdown"),
				WebApplication->AddUserMessageToConversationCalls[0].ToJson(true),
				ExpectedResponse.ToJson(true));
		}

		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestAddUserMessageToConversationNotLoaded,
		"AI.Assistant.WebApplication.AddUserMessageToConversationNotLoaded",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestAddUserMessageToConversationNotLoaded::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;

		WebApplication->AddUserMessageToConversation(CreateUserMessage());
		(void)TestEqual(
			TEXT("NoWebApis"), WebApplicationWithTracker.WebApiTracker.WebApis.Num(), 0);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestAddUserMessageToConversation,
		"AI.Assistant.WebApplication.AddUserMessageToConversation",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestAddUserMessageToConversation::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		WebApplication->AddUserMessageToConversation(CreateUserMessage());
		auto WebApi = WebApplicationWithTracker.GetWebApi();
		if (!WebApi) return false;

		(void)WebApi->TestExpectAsyncFunctionCallAndComplete(
			*this, nullptr, TEXT("addMessageToConversation"), *CreateUserMessage().ToJson(false),
			TEXT("{}"), false);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestAddUserMessageToConversationBeforeLoad,
		"AI.Assistant.WebApplication.AddUserMessageToConversationBeforeLoad",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestAddUserMessageToConversationBeforeLoad::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;

		WebApplication->AddUserMessageToConversation(CreateUserMessage());

		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		auto WebApi = WebApplicationWithTracker.GetWebApi();
		if (!WebApi) return false;

		(void)WebApi->TestExpectAsyncFunctionCallAndComplete(
			*this, nullptr, TEXT("addMessageToConversation"), *CreateUserMessage().ToJson(false),
			TEXT("{}"), false);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAIAssistantWebApplicationTestAddUserMessageToConversationAfterNewConversation,
		"AI.Assistant.WebApplication.AddUserMessageToConversationAfterNewConversation",
		AIAssistantTest::Flags);

	bool FAIAssistantWebApplicationTestAddUserMessageToConversationAfterNewConversation::RunTest(
		const FString& UnusedParameters)
	{
		FWebApplicationWithTracker WebApplicationWithTracker(*this);
		auto WebApplication = WebApplicationWithTracker.WebApplication;
		if (!WebApplicationWithTracker.EnsureInitialized()) return false;

		WebApplication->CreateConversation();
		WebApplication->AddUserMessageToConversation(CreateUserMessage());

		auto WebApi = WebApplicationWithTracker.GetWebApi();
		if (!WebApi) return false;

		(void)TestEqual(
			TEXT("NoMessageAddedToConversation"),
			WebApi->FindExecutedAsyncFunctions(
				nullptr, TEXT("addMessageToConversation")).Num(), 0);

		(void)WebApplicationWithTracker.TestExpectCreateConversation();

		(void)WebApi->TestExpectAsyncFunctionCallAndComplete(
			*this, nullptr, TEXT("addMessageToConversation"), *CreateUserMessage().ToJson(false),
			TEXT("{}"), false);
		return true;
	}
}

#endif
