// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/ToolCallAsyncResultTest.h"

#if WITH_EDITOR
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Editor/TransBuffer.h"
#endif

#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "Tasks/Task.h"
#include "Dom/JsonObject.h"
#include "Misc/AssertionMacros.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "HAL/Event.h"
#include "Templates/FunctionFwd.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Field.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"
#include "UObject/UnrealType.h"

#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/JsonValueOrError.h"
#include "ToolsetRegistry/ToolCallAsyncResult.h"
#include "ToolsetRegistry/ToolCallAsyncResultFutureHandler.h"
#include "ToolsetRegistry/ToolsetJson.h"
#include "ToolsetRegistryTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

// On destruction or when calling Validate(), validates the completion of a UToolCallAsyncResult.
class FToolCallAsyncResultCompletionValidator
{
public:
	enum class EResultHandlerMode
	{
		// Enable the result handler on construction.
		Enabled,
		// Delay construction of the result handler until it's accessed.
		Deferred,
	};

public:
	FToolCallAsyncResultCompletionValidator(
		FAutomationTestBase& TestCaseIn,
		TObjectPtr<UToolCallAsyncResult> ResultIn,
		EResultHandlerMode ResultHandlerMode = EResultHandlerMode::Enabled) :
		TestCase(TestCaseIn),
		Result(ResultIn)
	{
		if (ResultHandlerMode == EResultHandlerMode::Enabled) EnsureResultHandler();
	}

	virtual ~FToolCallAsyncResultCompletionValidator()
	{
		if (!bValidated) Validate();
	}

	// Prevent copy.
	FToolCallAsyncResultCompletionValidator(
		const FToolCallAsyncResultCompletionValidator&) = delete;
	FToolCallAsyncResultCompletionValidator& operator=(
		const FToolCallAsyncResultCompletionValidator&) = delete;

	// Check all expectations.
	void Validate()
	{
		check(Result);
		if (bShouldComplete)
		{
			// Verify a complete result.
			TestCase.TestTrue(TEXT("Result is complete"), Result->bIsComplete);
			if (ExpectedError.IsEmpty())
			{
				EnsureResultCompletedWithValue(GetExpectedJsonValueString());
			}
			else
			{
				EnsureResultCompletedWithError(ExpectedError, ExpectedError);
			}
		}
		else
		{
			EnsureResultIsNotComplete();
		}
		bValidated = true;
	}

	FToolCallAsyncResultCompletionValidator& ExpectShouldComplete(
		bool bShouldCompleteIn)
	{
		bShouldComplete = bShouldCompleteIn;
		return *this;
	}

	FToolCallAsyncResultCompletionValidator& ExpectError(
		const FString& Error)
	{
		ExpectedError = Error;
		return *this;
	}

	// A value must be expected to validate a result returns either a value or no value.
	FToolCallAsyncResultCompletionValidator& ExpectJsonValue(
		TSharedPtr<FJsonValue> JsonValue)
	{
		ExpectedJsonValue = JsonValue;
		return *this;
	}

	// Ensure a result handler is created and subscribe to the result.
	void EnsureResultHandler()
	{
		if (!ResultHandler)
		{
			ResultHandler = UToolCallAsyncResultFutureHandler::Create(Result.Get());
			ResultHandlerFuture.Emplace(ResultHandler->GetValueAsJson());
		}
	}

	TStrongObjectPtr<UToolCallAsyncResultFutureHandler> GetResultHandler()
	{
		EnsureResultHandler();
		return ResultHandler;
	}

	TFuture<UE::ToolsetRegistry::FJsonValueOrError>& GetResultHandlerFuture()
	{
		EnsureResultHandler();
		return ResultHandlerFuture.GetValue();
	}

	FAutomationTestBase& GetTestCase() { return TestCase; }

	FString GetExpectedJsonValueString() const
	{
		check(ExpectedJsonValue);
		return UE::ToolsetRegistry::Internal::JsonToString(ExpectedJsonValue.ToSharedRef());
	}

	void EnsureResultCompletedWithValue(const FString& ExpectedJsonValueString)
	{
		// With no error.
		TestCase.TestEqual(TEXT("Result has no error"), Result->Error, TEXT(""));
		// NOTE: The JSON value is tested indirectly by converting to a string.
		if (ExpectedJsonValue)
		{
			TestCase.TestTrue(TEXT("Result has JSON value"),
				Result->GetValueAsJson().IsValid());
			TestCase.TestEqual(
				TEXT("Result matches expected JSON string"),
				Result->GetValueAsJsonString(), ExpectedJsonValueString);
		}

		// Verify the OnCompleted event fired and was handled by the handler.
		if (ResultHandlerFuture.IsSet() &&
			TestCase.TestTrue(
				TEXT("Handler was signaled"), ResultHandlerFuture->IsReady()) &&
			TestCase.TestTrue(
				TEXT("Handler result has value"), ResultHandlerFuture->Get().HasValue()))
		{
			TestCase.TestEqual(
				TEXT("Handler result value"),
				UE::ToolsetRegistry::Internal::JsonToString(
					ResultHandlerFuture->Get().GetValue().ToSharedRef()),
				ExpectedJsonValueString);
		}
	}

	void EnsureResultCompletedWithError(
		const FString& InExpectedError, const FString ExpectedHandlerError)
	{
		// That reports an error.
		TestCase.TestEqual(TEXT("Result has an error"), Result->Error, InExpectedError);
		if (ExpectedJsonValue)
		{
			TestCase.TestFalse(
				TEXT("Result has no JSON value"), Result->GetValueAsJson().IsValid());
		}
		TestCase.TestEqual(
			TEXT("Result has no JSON string"), Result->GetValueAsJsonString(), TEXT(""));

		// Verify the OnCompleted event fired and was handled by the handler.
		if (ResultHandlerFuture.IsSet() &&
			TestCase.TestTrue(TEXT("Handler was signaled"), ResultHandlerFuture->IsReady()) &&
			TestCase.TestTrue(
				TEXT("Handler result has error"),
				ResultHandlerFuture->Get().HasError()))
		{
			TestCase.TestEqual(
				TEXT("Handler result error"),
				ResultHandlerFuture->Get().GetError(), ExpectedHandlerError);
		}
	}

	void EnsureResultIsNotComplete()
	{
		// Verify a result that isn't complete.
		TestCase.TestFalse(TEXT("Result is not complete"), Result->bIsComplete);
		TestCase.TestEqual(TEXT("Result has no error"), Result->Error, TEXT(""));
		if (ExpectedJsonValue)
		{
			TestCase.TestFalse(TEXT("Result has no JSON value"), Result->GetValueAsJson().IsValid());
		}
		TestCase.TestEqual(
			TEXT("Result has no JSON string"), Result->GetValueAsJsonString(), TEXT(""));

		// Verify the OnCompleted event has not fired.
		TestCase.TestFalse(
			TEXT("Result handler future is not complete"),
			ResultHandlerFuture.IsSet() && ResultHandlerFuture->IsReady());
	}

private:
	FAutomationTestBase& TestCase;
	TStrongObjectPtr<UToolCallAsyncResult> Result;
	TStrongObjectPtr<UToolCallAsyncResultFutureHandler> ResultHandler;
	TOptional<TFuture<UE::ToolsetRegistry::FJsonValueOrError>> ResultHandlerFuture;
	bool bShouldComplete = true;
	FString ExpectedError;
	TSharedPtr<FJsonValue> ExpectedJsonValue;
	bool bValidated = false;
};

namespace
{
	// Handle to a task started with ExecuteOnThread.
	template<typename ReturnT>
	class FExecuteOnThreadHandle
	{
	public:
		FExecuteOnThreadHandle(
			TSharedPtr<FEventRef> InRunTaskEvent,
			TFuture<ReturnT>&& InReturnValueFuture) :
			ReturnValueFuture(MoveTemp(InReturnValueFuture)),
			RunTaskEvent(InRunTaskEvent)
		{
		}

		// Prevent copy.
		FExecuteOnThreadHandle(const FExecuteOnThreadHandle&) = delete;
		FExecuteOnThreadHandle& operator=(const FExecuteOnThreadHandle&) = delete;

		// Start the task associated with this handle.
		void Start() { RunTaskEvent->Get()->Trigger(); }

		// Get the return value of the task.
		ReturnT ReturnValue() const { return ReturnValueFuture.Get();  }

	private:
		TFuture<ReturnT> ReturnValueFuture;
		TSharedPtr<FEventRef> RunTaskEvent;
	};

	// Start a thread, wait until ExecuteOnThreadHandle::Start() is called and then run
	// Callable.
	template<typename CallableType>
	auto ExecuteOnThread(CallableType&& Callable) ->
		TSharedPtr<FExecuteOnThreadHandle<decltype(Forward<CallableType>(Callable)())>>
	{
		TSharedPtr<FEventRef> RunTaskEvent = MakeShared<FEventRef>();
		auto ReturnValueFuture = Async(
			EAsyncExecution::Thread,
			[RunTaskEvent, Callable = MoveTemp(Callable)]() -> auto
			{
				RunTaskEvent->Get()->Wait();
				return Callable();
			});
		return MakeShared<FExecuteOnThreadHandle<decltype(Forward<CallableType>(Callable)())>>(
			RunTaskEvent, MoveTemp(ReturnValueFuture));
	}

	// Modify an async result in a latent command and then validate its state.
	class FModifyAndValidateAsyncResultCommand
	{
	private:
		struct FState
		{
			TSharedPtr<FToolCallAsyncResultCompletionValidator> Validator;
			TFunction<bool()> ModifyResult;
			bool bHasModifiedResult = false;
		};

	public:
		static FUntilCommand* Create(
			TSharedPtr<FToolCallAsyncResultCompletionValidator> InValidator,
			TFunction<bool()>&& InModifyResult)
		{
			auto State = MakeShared<FState>();
			State->Validator = InValidator;
			State->ModifyResult = InModifyResult;
			return new FUntilCommand(
				[State]() -> bool
				{
					if (!State->bHasModifiedResult)
					{
						if (!State->ModifyResult()) return true;
						State->bHasModifiedResult = true;
					}

					// Wait for the async result to complete.
					if (!State->Validator->GetResultHandlerFuture().IsReady()) return false;

					State->Validator->Validate();
					return true;
				});
		}

		static FUntilCommand* Create(
			TSharedPtr<FToolCallAsyncResultCompletionValidator> Validator,
			TSharedPtr<FExecuteOnThreadHandle<bool>> ExecuteOnThreadHandle,
			FString ExecuteOnThreadTaskDescription)
		{
			return Create(
				Validator,
				[ExecuteOnThreadHandle, ExecuteOnThreadTaskDescription, Validator]() -> bool
				{
					ExecuteOnThreadHandle->Start();
					return Validator->GetTestCase().TestTrue(
						*ExecuteOnThreadTaskDescription, ExecuteOnThreadHandle->ReturnValue());
				});
		}
	};

}  // namespace

void FToolCallAsyncResultBaseSpec::Define()
{
	static const FString FakeError(TEXT("Failed"));

	// If we can't create a result, skip all tests.
	if (!CreateResult) return;

	BeforeEach([this]()
	{
		Result = CreateResult();
	});

	It(TEXT("Should not be complete on construction"), [this]()
	{
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectShouldComplete(false);
	});

	It(TEXT("Should not send completion if not complete"), [this]()
	{
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectShouldComplete(false);
		TestFalse(TEXT("Not complete"), Result->BroadcastOnCompletedIfComplete());
	});

	It(TEXT("Should complete when an error is set"), [this]()
	{
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectError(FakeError);
		TestTrue(TEXT("Set error returns true"), Result->SetError(FakeError));
	});

	It(TEXT("Should send completion with an error when already completed"), [this]()
	{
		Result->SetError(FakeError);
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectError(FakeError);
		TestTrue(TEXT("Is complete"), Result->bIsComplete);
	});

	It(TEXT("Should fail when an empty error is set"), [this]()
	{
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectShouldComplete(false);
		AddExpectedMessage(
			TEXT("Attempted to complete '.*' with an empty error!"),
			ELogVerbosity::Type::Error, EAutomationExpectedMessageFlags::Contains, 1, true);
		TestFalse(TEXT("Set an empty error returns false"), Result->SetError(TEXT("")));
	});

	It(TEXT("Should fail when an error is set more than once"), [this]()
	{
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectError(FakeError);
		Result->SetError(FakeError);
		AddExpectedMessage(
			TEXT("Unable to complete '.*' more than once"),
			ELogVerbosity::Type::Error, EAutomationExpectedMessageFlags::Contains, 1, true);
		TestFalse(TEXT("Set error twice returns false"), Result->SetError(FakeError));
	});

	It(TEXT("Should complete when an error is set from another thread"), [this]()
	{
		auto Validator =
			MakeShared<FToolCallAsyncResultCompletionValidator>(*this, Result);
		Validator->ExpectError(FakeError);

		AddCommand(
			FModifyAndValidateAsyncResultCommand::Create(
				Validator,
				ExecuteOnThread([this]() -> bool { return Result->SetError(FakeError); }),
				TEXT("Scheduled set error")));
	});

	It(TEXT("Should send completion with an error on broadcast from another thread"), [this]()
	{
		Result->SetError(FakeError);
		auto Validator =
			MakeShared<FToolCallAsyncResultCompletionValidator>(
				*this, Result,
				FToolCallAsyncResultCompletionValidator::EResultHandlerMode::Deferred);
		Validator->ExpectError(FakeError);

		AddCommand(
			FModifyAndValidateAsyncResultCommand::Create(
				Validator,
				ExecuteOnThread(
					[this]() -> bool
					{
						return Result->BroadcastOnCompletedIfComplete();
					}),
				TEXT("Schedule broadcast on completed")));
	});

	It(TEXT("Can unsubscribe from a result"), [this]()
	{
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectShouldComplete(false);
		Validator.Validate();
		Validator.GetResultHandler()->Unsubscribe();
		Result->SetError(FakeError);  // Should have no effect on the unsubscribed handler.

		Validator.EnsureResultCompletedWithError(
			FakeError, UToolCallAsyncResultFutureHandler::CanceledError);
	});

	// If a value setter and expected value are not set, skip value tests.
	if (!(SetResultValue && ExpectedJsonValue)) return;

	It(TEXT("Should complete when a value is set"), [this]()
	{
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectJsonValue(ExpectedJsonValue);
		TestTrue(TEXT("Successfully set value"), SetResultValue());
	});

	It(TEXT("Should send completion with a value when already completed"), [this]()
	{
		SetResultValue();
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectJsonValue(ExpectedJsonValue);
	});

	It(TEXT("Should fail when a value is set more than once"), [this]()
	{
		FToolCallAsyncResultCompletionValidator Validator(*this, Result);
		Validator.ExpectJsonValue(ExpectedJsonValue);
		SetResultValue();
		AddExpectedMessage(
			TEXT("Unable to complete '.*' more than once"),
			ELogVerbosity::Type::Error, EAutomationExpectedMessageFlags::Contains, 1, true);
		(void)TestFalse(TEXT("Setting the value twice should fail"), SetResultValue());
	});

	It(TEXT("Should complete when a value is set from another thread"), [this]()
	{
		auto Validator = MakeShared<
			FToolCallAsyncResultCompletionValidator>(*this, Result);
		Validator->ExpectJsonValue(ExpectedJsonValue);

		AddCommand(
			FModifyAndValidateAsyncResultCommand::Create(
				Validator,
				ExecuteOnThread([this]() -> bool { return SetResultValue(); }),
				TEXT("Schedule set value")));
	});

	It(TEXT("Should send completion with a value on broadcast from another thread"), [this]()
	{
		SetResultValue();
		auto Validator =
			MakeShared<FToolCallAsyncResultCompletionValidator>(
				*this, Result,
				FToolCallAsyncResultCompletionValidator::EResultHandlerMode::Deferred);
		Validator->ExpectJsonValue(ExpectedJsonValue);

		AddCommand(
			FModifyAndValidateAsyncResultCommand::Create(
				Validator,
				ExecuteOnThread(
					[this]() -> bool
					{
						return Result->BroadcastOnCompletedIfComplete();
					}),
				TEXT("Schedule broadcast on completed")));
	});

	It(TEXT("Should provide the value's JSON schema"), [this]()
	{
		using namespace UE::ToolsetRegistry::Internal;

		// This is a bit odd since it partially mirrors the implementation. However, the
		// alternative would be to force all value types to specify their expected schema.
		FProperty* Property = Result->GetClass()->FindPropertyByName(TEXT("Value"));
		if (!Property) return;  // No value, ignore

		TSharedPtr<FJsonObject> ExpectedSchema = ToolsetJson::PropertyToJsonSchema(Property);
		if (!TestTrue(TEXT("Value has schema"), ExpectedSchema.IsValid())) return;

		TestEqual(
			TEXT("Value schema"),
			JsonToString(UToolCallAsyncResult::GetValueJsonSchema(Result->GetClass())),
			JsonToString(ExpectedSchema.ToSharedRef()));
	});
}

// Test functionality of UToolCallAsyncResult where there is no way to successfully complete.
class FToolCallAsyncResultNoCompletionSpec :
	public FToolCallAsyncResultBaseSpec
{
public:
	using BaseSpec::BaseSpec;

	AUTORTFM_DISABLE
	virtual void Define() override
	{
		SetupCreateResult<UToolCallAsyncResult>();
		BaseSpec::Define();
	}

	virtual FString GetBeautifiedTestName() const override
	{
		return TEXT("AIAssistant.ToolsetRegistry.ToolCallAsyncResult.NoCompletion");
	}
};

namespace
{
	FToolCallAsyncResultNoCompletionSpec FToolCallAsyncResultNoCompletionSpecInstance(
		TEXT("FToolCallAsyncResultNoCompletionSpec"));
}

BEGIN_DEFINE_SPEC(
	FToolCallAsyncResultTestProperty,
	"AIAssistant.ToolsetRegistry.ToolCallAsyncResult.Property",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FToolCallAsyncResultTestProperty)

void FToolCallAsyncResultTestProperty::Define()
{
	Describe(TEXT("MatchesProperty"), [this]()
	{
		It(TEXT("Should match an async result class"), [this]()
		{
			// NOTE: The additional null pointer checks in the following conditionals are to
			// silence false positive null pointer deferences flagged by MSVC's static analyzer.
			UFunction* Function = UToolCallAsyncResultReturnPropertyTest::FindTestFunction();
			if (!TestTrue(TEXT("Has test function"), Function != nullptr) || !Function) return;
			FProperty* ReturnProperty = Function->GetReturnProperty();
			if (!TestTrue(TEXT("Has return property"), ReturnProperty != nullptr)
				|| !ReturnProperty)
			{
				return;
			}
			UClass* ReturnClass = UToolCallAsyncResult::MatchesProperty(ReturnProperty);
			if (!TestTrue(TEXT("Is a class"), ReturnClass != nullptr) || !ReturnClass)
			{
				return;
			}
			TestTrue(
				TEXT("Returns async result class"),
				ReturnClass->IsChildOf<UToolCallAsyncResult>());
		});

		It(TEXT("Should not match a non-async result class"), [this]()
		{
			UFunction* Function = UToolCallAsyncResultReturnPropertyTest::FindTestFunction();
			if (!TestTrue(TEXT("Has test function"), Function != nullptr) || !Function) return;
			FProperty* Argument = Function->FindPropertyByName(TEXT("Subject"));
			if (!TestTrue(TEXT("Has argument"), Argument != nullptr) || !Argument) return;
			TestTrue(
				TEXT("Does not match non-async result property"),
				UToolCallAsyncResult::MatchesProperty(Argument) == nullptr);
		});
	});
}

namespace
{
	UE::ToolsetRegistry::FToolCallContext ContextWithToken(
		UE::ToolsetRegistry::FToolCancellationToken Token)
	{
		UE::ToolsetRegistry::FToolCallContext Context;
		Context.CancellationToken = MoveTemp(Token);
		return Context;
	}
}

BEGIN_DEFINE_SPEC(
	FToolCallAsyncResultTestCancellation,
	"AIAssistant.ToolsetRegistry.ToolCallAsyncResult.Cancellation",
	ToolsetRegistryTest::Flags)
END_DEFINE_SPEC(FToolCallAsyncResultTestCancellation)

AUTORTFM_DISABLE
void FToolCallAsyncResultTestCancellation::Define()
{
	using namespace UE::ToolsetRegistry;

	It(TEXT("reports not canceled before any token is installed"), [this]
	{
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		TestFalse(TEXT("no token"), Result->IsCanceled());
	});

	It(TEXT("reports not canceled while its token's source is live"), [this]
	{
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		FToolCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		Result->SetToolCallContext(ContextWithToken(Source));
		TestFalse(TEXT("not canceled"), Result->IsCanceled());
	});

	It(TEXT("reflects cancellation of the installed token's source"), [this]
	{
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		FToolCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		Result->SetToolCallContext(ContextWithToken(Source));
		Source->Cancel();
		TestTrue(TEXT("canceled via source"), Result->IsCanceled());
	});

	It(TEXT("refuses a second tool call context rather than racing a poller"), [this]
	{
		// Installation happens after the tool's UFUNCTION has returned, so a tool may already be
		// polling.
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		FToolCancellationSource First = MakeShared<UE::Tasks::FCancellationToken>();
		FToolCancellationSource Second = MakeShared<UE::Tasks::FCancellationToken>();
		Result->SetToolCallContext(ContextWithToken(First));
		AddExpectedMessage(
			TEXT("'.*' already has a tool call context installed"),
			ELogVerbosity::Type::Error, EAutomationExpectedMessageFlags::Contains, 1, true);
		Result->SetToolCallContext(ContextWithToken(Second));
		Second->Cancel();
		TestFalse(TEXT("the rejected token is ignored"), Result->IsCanceled());
		First->Cancel();
		TestTrue(TEXT("the installed token still governs"), Result->IsCanceled());
	});

	It(TEXT("stays installable when a dispatch supplies no context"), [this]
	{
		// A dispatcher with nothing to attribute says so by passing nothing, rather than
		// fabricating an empty context that would consume the one install this result gets.
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		Result->SetToolCallContext(TOptional<FToolCallContext>());

		TestNull(TEXT("nothing installed"), Result->GetToolCallContext());

		FToolCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		Result->SetToolCallContext(ContextWithToken(Source));
		Source->Cancel();
		TestTrue(TEXT("a later install still takes effect"), Result->IsCanceled());
	});

	It(TEXT("treats a context carrying no fields as a deliberate install"), [this]
	{
		// Distinct from passing nothing: the dispatcher tracked this call and had nothing to
		// say about it, so the install is spent.
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		Result->SetToolCallContext(FToolCallContext{});

		TestNotNull(TEXT("installed"), Result->GetToolCallContext());

		AddExpectedMessage(
			TEXT("'.*' already has a tool call context installed"),
			ELogVerbosity::Type::Error, EAutomationExpectedMessageFlags::Contains, 1, true);
		FToolCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		Result->SetToolCallContext(ContextWithToken(Source));
		Source->Cancel();
		TestFalse(TEXT("the second install is refused"), Result->IsCanceled());
	});

	It(TEXT("does not complete the result when cancellation is requested"), [this]
	{
		// Completing here would pre-empt whatever the tool eventually reports, breaking the
		// complete-exactly-once contract.
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		FToolCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		Result->SetToolCallContext(ContextWithToken(Source));
		Source->Cancel();
		TestTrue(TEXT("cancellation observed"), Result->IsCanceled());
		TestFalse(TEXT("still incomplete"), Result->bIsComplete);
		TestTrue(TEXT("no error set"), Result->Error.IsEmpty());
	});

	It(TEXT("hands out no token before one is installed"), [this]
	{
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		TestFalse(TEXT("no token to give"), Result->GetCancellationToken().IsValid());
	});

	It(TEXT("hands out the installed token so a nested call shares this call's cancellation"),
		[this]
	{
		// The propagation seam: a tool dispatching a sub-tool passes its own result down, and
		// dispatch reads the token back out through here. Both calls then observe one source, so
		// stopping the parent stops the child.
		TStrongObjectPtr<UToolCallAsyncResult> Parent(NewObject<UToolCallAsyncResult>());
		FToolCancellationSource Source = MakeShared<UE::Tasks::FCancellationToken>();
		Parent->SetToolCallContext(ContextWithToken(Source));

		const FToolCancellationToken Inherited = Parent->GetCancellationToken();
		if (!TestTrue(TEXT("a token was handed out"), Inherited.IsValid()))
		{
			return;
		}
		TestFalse(TEXT("not canceled yet"), Inherited->IsCanceled());

		TStrongObjectPtr<UToolCallAsyncResult> Child(NewObject<UToolCallAsyncResult>());
		Child->SetToolCallContext(ContextWithToken(Inherited));
		Source->Cancel();
		TestTrue(TEXT("the parent observes cancellation"), Parent->IsCanceled());
		TestTrue(TEXT("so does the child, through the inherited token"), Child->IsCanceled());
	});
}

#if WITH_EDITOR

namespace UE::ToolsetRegistry::ToolCallAsyncResultTest
{
	// A capture buffer standing in for the one a host hands down on the context. Initialized
	// like the editor's own so installing it is representative.
	TStrongObjectPtr<UTransBuffer> MakeCaptureBuffer()
	{
		TStrongObjectPtr<UTransBuffer> Buffer(NewObject<UTransBuffer>(GetTransientPackage()));
		Buffer->Initialize(1 * 1024 * 1024);
		return Buffer;
	}

	UE::ToolsetRegistry::FToolCallContext ContextWithCaptureBuffer(UTransactor* Buffer)
	{
		UE::ToolsetRegistry::FToolCallContext Context;
		Context.CaptureBuffer = Buffer;
		return Context;
	}
}

BEGIN_DEFINE_SPEC(
	FToolCallAsyncResultTestCaptureStep,
	"AIAssistant.ToolsetRegistry.ToolCallAsyncResult.CaptureStep",
	ToolsetRegistryTest::Flags)
END_DEFINE_SPEC(FToolCallAsyncResultTestCaptureStep)

AUTORTFM_DISABLE
void FToolCallAsyncResultTestCaptureStep::Define()
{
	using namespace UE::ToolsetRegistry;
	using namespace UE::ToolsetRegistry::ToolCallAsyncResultTest;

	It(TEXT("installs the call's capture buffer for a step and restores the editor's after"),
		[this]
	{
		// The whole mechanism an async tool needs: its edits land in its own call's buffer, and
		// only while it is actually running a step. The carrier is what a stepped driver can
		// hold across the gaps, so it is what opens and closes the step.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		Result->SetToolCallContext(ContextWithCaptureBuffer(Buffer.Get()));

		UTransactor* const EditorsOwnBuffer = GEditor->Trans;

		TestTrue(TEXT("the step opens"), Result->BeginCaptureStep());
		TestTrue(TEXT("the call's buffer is installed during the step"),
			GEditor->Trans == static_cast<UTransactor*>(Buffer.Get()));

		Result->EndCaptureStep();
		TestTrue(TEXT("the editor's own buffer is back after the step"),
			GEditor->Trans == EditorsOwnBuffer);
	});

	It(TEXT("refuses a step when no context has been installed"), [this]
	{
		// A tool dispatched by a host that tracks nothing has nothing to capture into. It still
		// runs; it is just not attributed.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		UTransactor* const EditorsOwnBuffer = GEditor->Trans;

		AddExpectedMessage(
			TEXT("'.*' was asked for a capture step before a tool call context was installed"),
			ELogVerbosity::Type::Warning, EAutomationExpectedMessageFlags::Contains, 1, true);
		TestFalse(TEXT("no step to open"), Result->BeginCaptureStep());
		TestTrue(TEXT("the editor's buffer is untouched"), GEditor->Trans == EditorsOwnBuffer);
	});

	It(TEXT("refuses a step when the installed context carries no capture buffer"), [this]
	{
		// A host that identifies its calls but is not capturing their edits, so the context is
		// present and the buffer is not.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		Result->SetToolCallContext(FToolCallContext{});
		UTransactor* const EditorsOwnBuffer = GEditor->Trans;

		TestFalse(TEXT("no step to open"), Result->BeginCaptureStep());
		TestTrue(TEXT("the editor's buffer is untouched"), GEditor->Trans == EditorsOwnBuffer);
	});

	It(TEXT("reports no step to open when one is already open, leaving it installed"), [this]
	{
		// A caller that asks twice is told it acquired nothing, so its pairing logic will not
		// close a step it did not open. The buffer is already installed, so the inner work is
		// attributed to the same call either way.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		Result->SetToolCallContext(ContextWithCaptureBuffer(Buffer.Get()));

		UTransactor* const EditorsOwnBuffer = GEditor->Trans;
		TestTrue(TEXT("the first step opens"), Result->BeginCaptureStep());

		TestFalse(TEXT("the second acquires nothing"), Result->BeginCaptureStep());
		TestTrue(TEXT("and the first step's buffer is still installed"),
			GEditor->Trans == static_cast<UTransactor*>(Buffer.Get()));

		Result->EndCaptureStep();
		TestTrue(TEXT("one end closes the one step"), GEditor->Trans == EditorsOwnBuffer);
	});

	It(TEXT("ignores an end with no step open"), [this]
	{
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UTransBuffer> Buffer = MakeCaptureBuffer();
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		Result->SetToolCallContext(ContextWithCaptureBuffer(Buffer.Get()));

		UTransactor* const EditorsOwnBuffer = GEditor->Trans;
		Result->EndCaptureStep();
		Result->EndCaptureStep();
		TestTrue(TEXT("the editor's buffer is untouched"), GEditor->Trans == EditorsOwnBuffer);
	});

	It(TEXT("installs each call's own buffer"), [this]
	{
		// Why the step lives on the carrier rather than on the registry: overlapping calls each
		// capture into their own buffer, so there is no one "currently executing" call to ask.
		if (!TestNotNull(TEXT("the editor is available"), GEditor))
		{
			return;
		}

		TStrongObjectPtr<UTransBuffer> FirstBuffer = MakeCaptureBuffer();
		TStrongObjectPtr<UTransBuffer> SecondBuffer = MakeCaptureBuffer();
		TStrongObjectPtr<UToolCallAsyncResult> First(NewObject<UToolCallAsyncResult>());
		TStrongObjectPtr<UToolCallAsyncResult> Second(NewObject<UToolCallAsyncResult>());
		First->SetToolCallContext(ContextWithCaptureBuffer(FirstBuffer.Get()));
		Second->SetToolCallContext(ContextWithCaptureBuffer(SecondBuffer.Get()));

		UTransactor* const EditorsOwnBuffer = GEditor->Trans;

		TestTrue(TEXT("the first call's step opens"), First->BeginCaptureStep());
		TestTrue(TEXT("the first call's buffer is installed"),
			GEditor->Trans == static_cast<UTransactor*>(FirstBuffer.Get()));
		First->EndCaptureStep();

		TestTrue(TEXT("the second call's step opens"), Second->BeginCaptureStep());
		TestTrue(TEXT("the second call's buffer is installed"),
			GEditor->Trans == static_cast<UTransactor*>(SecondBuffer.Get()));
		Second->EndCaptureStep();

		TestTrue(TEXT("the editor's own buffer is back"), GEditor->Trans == EditorsOwnBuffer);
	});
}

#endif // WITH_EDITOR

BEGIN_DEFINE_SPEC(
	FToolCallAsyncResultTestCompletionClaim,
	"AIAssistant.ToolsetRegistry.ToolCallAsyncResult.CompletionClaim",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FToolCallAsyncResultTestCompletionClaim)

AUTORTFM_DISABLE
void FToolCallAsyncResultTestCompletionClaim::Define()
{
	It(TEXT("rejects a second completion attempted before the first reaches the game thread"), [this]
	{
		// Both calls run off the game thread, so neither completion has executed by the time the
		// second is attempted. bIsComplete is still false in that window, so gating on it lets
		// both callers through and runs SetFinalState twice; the claim is what closes it.
		TStrongObjectPtr<UToolCallAsyncResult> Result(NewObject<UToolCallAsyncResult>());
		AddExpectedMessage(
			TEXT("Unable to complete '.*' more than once"),
			ELogVerbosity::Type::Error, EAutomationExpectedMessageFlags::Contains, 1, true);

		bool bFirstAccepted = false;
		bool bSecondAccepted = false;
		UToolCallAsyncResult* Subject = Result.Get();
		TFuture<void> Attempts = Async(
			EAsyncExecution::Thread,
			[Subject, &bFirstAccepted, &bSecondAccepted]() -> void
			{
				bFirstAccepted = Subject->SetError(TEXT("first"));
				bSecondAccepted = Subject->SetError(TEXT("second"));
			});
		Attempts.Wait();

		TestTrue(TEXT("the first completion is accepted"), bFirstAccepted);
		TestFalse(TEXT("the second completion is rejected"), bSecondAccepted);

		// Run the queued completion so it publishes, and confirm the rejected caller did not
		// overwrite the winner on its way out.
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		TestEqual(TEXT("the winning error is the one published"), Result->Error, TEXT("first"));
	});

	It(TEXT("does not resolve a late subscriber until the claimed completion has published"), [this]
	{
		// A worker claims the completion and queues the final state for the game thread. A
		// subscriber attaching before that queued work runs must not be resolved from the
		// half-completed result: Error is still empty at this point, so resolving here hands the
		// caller a success carrying a value the tool never set, and the subsequent
		// OnCompleted.Clear() drops the listener so the real error is never delivered.
		// ObjectFunctionToolCall subscribes exactly here - after the tool's UFUNCTION returned.
		TStrongObjectPtr<UToolCallAsyncResultVoid> Result(NewObject<UToolCallAsyncResultVoid>());
		UToolCallAsyncResult* Subject = Result.Get();
		TFuture<void> Claimed = Async(
			EAsyncExecution::Thread,
			[Subject]() -> void { Subject->SetError(TEXT("tool failed")); });
		Claimed.Wait();

		// Waiting on the worker does not pump the game thread, so the final state is still queued.
		if (!TestTrue(TEXT("the error has not published yet"), Result->Error.IsEmpty())) return;

		TStrongObjectPtr<UToolCallAsyncResultFutureHandler> Handler =
			UToolCallAsyncResultFutureHandler::Create(Result.Get());
		TFuture<UE::ToolsetRegistry::FJsonValueOrError> Value = Handler->GetValueAsJson();
		TestFalse(TEXT("the subscriber is not resolved from a half-completed result"),
			Value.IsReady());
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS