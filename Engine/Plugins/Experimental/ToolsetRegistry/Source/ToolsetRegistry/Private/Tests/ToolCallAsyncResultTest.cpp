// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tests/ToolCallAsyncResultTest.h"

#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Misc/AssertionMacros.h"
#include "Misc/AutomationTest.h"
#include "HAL/Event.h"
#include "Templates/FunctionFwd.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "ToolsetRegistry/JsonConversion.h"
#include "ToolsetRegistry/JsonValueOrError.h"
#include "ToolsetRegistry/ToolCallAsyncResult.h"

#if WITH_DEV_AUTOMATION_TESTS

// On destruction or when calling Validate(), validates the completion of a UToolCallAsyncResult.
class FToolCallAsyncResultCompletionValidator
{
public:
	FToolCallAsyncResultCompletionValidator(
		FAutomationTestBase& TestCaseIn,
		TObjectPtr<UToolCallAsyncResult> ResultIn) :
		TestCase(TestCaseIn),
		Result(ResultIn),
		ResultHandler(UToolCallAsyncResultFutureHandler::Create(ResultIn)),
		ResultHandlerFuture(ResultHandler->GetValueAsJson())
	{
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

	TStrongObjectPtr<UToolCallAsyncResultFutureHandler> GetResultHandler() const
	{
		return ResultHandler;
	}

	TFuture<UE::ToolsetRegistry::FJsonValueOrError>&
	GetResultHandlerFuture()
	{
		return ResultHandlerFuture;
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
		if (TestCase.TestTrue(
				TEXT("Handler was signaled"), ResultHandlerFuture.IsReady()) &&
			TestCase.TestTrue(
				TEXT("Handler result has value"), ResultHandlerFuture.Get().HasValue()))
		{
			TestCase.TestEqual(
				TEXT("Handler result value"),
				UE::ToolsetRegistry::Internal::JsonToString(
					ResultHandlerFuture.Get().GetValue().ToSharedRef()),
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
		if (TestCase.TestTrue(TEXT("Handler was signaled"), ResultHandlerFuture.IsReady()) &&
			TestCase.TestTrue(
				TEXT("Handler result has error"),
				ResultHandlerFuture.Get().HasError()))
		{
			TestCase.TestEqual(
				TEXT("Handler result error"),
				ResultHandlerFuture.Get().GetError(), ExpectedHandlerError);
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
			ResultHandlerFuture.IsReady());
	}

private:
	FAutomationTestBase& TestCase;
	TStrongObjectPtr<UToolCallAsyncResult> Result;
	TStrongObjectPtr<UToolCallAsyncResultFutureHandler> ResultHandler;
	TFuture<UE::ToolsetRegistry::FJsonValueOrError> ResultHandlerFuture;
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
	class FModifyAndValidateAsyncResultCommand : public IAutomationLatentCommand
	{
	public:
		FModifyAndValidateAsyncResultCommand(
			TSharedPtr<FToolCallAsyncResultCompletionValidator> InValidator,
			TFunction<bool()>&& InModifyResult) :
			Validator(InValidator),
			ModifyResult(InModifyResult),
			UntilCommand(
				[this]() -> bool
				{
					if (!bHasModifiedResult)
					{
						if (!ModifyResult()) return true;
						bHasModifiedResult = true;
					}

					// Wait for the async result to complete.
					if (!Validator->GetResultHandlerFuture().IsReady()) return false;

					Validator->Validate();
					return true;
				})
		{
		}

		FModifyAndValidateAsyncResultCommand(
			TSharedPtr<FToolCallAsyncResultCompletionValidator> InValidator,
			TSharedPtr<FExecuteOnThreadHandle<bool>> ExecuteOnThreadHandle,
			FString ExecuteOnThreadTaskDescription) :
			FModifyAndValidateAsyncResultCommand(
				InValidator,
				[this, ExecuteOnThreadHandle, ExecuteOnThreadTaskDescription]() -> bool
				{
					ExecuteOnThreadHandle->Start();
					return Validator->GetTestCase().TestTrue(
						*ExecuteOnThreadTaskDescription, ExecuteOnThreadHandle->ReturnValue());
				})
		{
		}

		virtual bool Update() override
		{
			return UntilCommand.Update();
		}

	private:
		TSharedPtr<FToolCallAsyncResultCompletionValidator> Validator;
		TFunction<bool()> ModifyResult;
		bool bHasModifiedResult = false;
		FUntilCommand UntilCommand;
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
		TestTrue(TEXT("Is complete"), Result->BroadcastOnCompletedIfComplete());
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
		auto Validator = MakeShared<
			FToolCallAsyncResultCompletionValidator>(*this, Result);
		Validator->ExpectError(FakeError);

		AddCommand(
			new FModifyAndValidateAsyncResultCommand(
				Validator,
				ExecuteOnThread([this]() -> bool { return Result->SetError(FakeError); }),
				TEXT("Scheduled set error")));
	});

	It(TEXT("Should send completion with an error on broadcast from another thread"), [this]()
	{
		Result->SetError(FakeError);
		auto Validator = MakeShared<FToolCallAsyncResultCompletionValidator>(*this, Result);
		Validator->ExpectError(FakeError);

		AddCommand(
			new FModifyAndValidateAsyncResultCommand(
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
		Result->BroadcastOnCompletedIfComplete();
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
			new FModifyAndValidateAsyncResultCommand(
				Validator,
				ExecuteOnThread([this]() -> bool { return SetResultValue(); }),
				TEXT("Schedule set value")));
	});

	It(TEXT("Should send completion with a value on broadcast from another thread"), [this]()
	{
		SetResultValue();
		auto Validator = MakeShared<
			FToolCallAsyncResultCompletionValidator>(*this, Result);
		Validator->ExpectJsonValue(ExpectedJsonValue);

		AddCommand(
			new FModifyAndValidateAsyncResultCommand(
				Validator,
				ExecuteOnThread(
					[this]() -> bool
					{
						return Result->BroadcastOnCompletedIfComplete();
					}),
				TEXT("Schedule broadcast on completed")));
	});
}

// Test functionality of UToolCallAsyncResult where there is no way to successfully complete.
class FToolCallAsyncResultNoCompletionSpec :
	public FToolCallAsyncResultBaseSpec
{
public:
	using BaseSpec::BaseSpec;

	virtual void Define() override
	{
		SetupCreateResult<UToolCallAsyncResult>();
		BaseSpec::Define();
	}

	virtual FString GetBeautifiedTestName() const override
	{
		return TEXT("AI.ToolsetRegistry.ToolCallAsyncResult.NoCompletion");
	}
};

namespace
{
	FToolCallAsyncResultNoCompletionSpec FToolCallAsyncResultNoCompletionSpecInstance(
		TEXT("FToolCallAsyncResultNoCompletionSpec"));
}

#endif  // WITH_DEV_AUTOMATION_TESTS