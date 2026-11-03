// Copyright Epic Games, Inc. All Rights Reserved.

#include "LevelEditorSubsystem.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/BlueprintExceptionInfo.h"
#include "Containers/UnrealString.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/UnrealMemory.h"
#include "IAssetViewport.h"
#include "LevelEditor.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/Script.h"
#include "UObject/Stack.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace UE::LevelEditor::PlaySettingsTests
{
	/**
	 * One reflected call to a UFUNCTION, made through ProcessEvent so it runs inside a script frame the way
	 * Python runs it. Script errors raised during the call are captured, and the call claims them with
	 * FScopedClaimScriptException so listeners that honor claims, such as the Python script exception
	 * capture, leave them alone. Other listeners still receive them.
	 *
	 * A missing function or parameter is reported as a test error instead of asserting, so a rename fails
	 * this test and not the whole automation run.
	 */
	class FScriptCall
	{
	public:
		FScriptCall(FAutomationTestBase& InTest, UObject* InTarget, FName FunctionName)
			: Test(InTest)
			, Target(InTarget)
			, Function(InTarget->FindFunction(FunctionName))
		{
			if (!Function)
			{
				Test.AddError(FString::Printf(TEXT("Function '%s' was not found on %s."), *FunctionName.ToString(), *InTarget->GetClass()->GetName()));
				return;
			}

			Params = static_cast<uint8*>(FMemory::Malloc(FMath::Max<int32>(Function->GetStructureSize(), 1), Function->GetMinAlignment()));
			Function->InitializeStruct(Params);
		}

		~FScriptCall()
		{
			if (Function)
			{
				Function->DestroyStruct(Params);
				FMemory::Free(Params);
			}
		}

		FScriptCall(const FScriptCall&) = delete;
		FScriptCall& operator=(const FScriptCall&) = delete;

		/**
		 * The storage of the named parameter or of "ReturnValue", or null with a test error if there is none.
		 * ValueType must match the property's C++ type.
		 */
		template<typename ValueType>
		ValueType* FindParam(FName Name)
		{
			FProperty* Property = Function ? Function->FindPropertyByName(Name) : nullptr;
			if (!Property)
			{
				if (Function)
				{
					Test.AddError(FString::Printf(TEXT("Function '%s' has no parameter named '%s'."), *Function->GetName(), *Name.ToString()));
				}
				return nullptr;
			}
			return Property->ContainerPtrToValuePtr<ValueType>(Params);
		}

		/** Invokes the function and returns the script errors it raised, one per line. Does nothing if the function was not found. */
		FString CallAndCaptureErrors()
		{
			FString Errors;
			if (!Function)
			{
				return Errors;
			}

			FScopedClaimScriptException Claim;
			const FDelegateHandle Handle = FBlueprintCoreDelegates::OnScriptException.AddLambda(
				[&Errors](const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info)
				{
					if (!Errors.IsEmpty())
					{
						Errors += TEXT("\n");
					}
					Errors += Info.GetDescription().ToString();
				});
			Target->ProcessEvent(Function, Params);
			FBlueprintCoreDelegates::OnScriptException.Remove(Handle);
			return Errors;
		}

	private:
		FAutomationTestBase& Test;
		UObject* Target;
		UFunction* Function;
		uint8* Params = nullptr;
	};

	ULevelEditorSubsystem* GetSubsystem()
	{
		return GEditor ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
	}

	/** The user's Editor Preferences, which a request-scoped session must leave alone. */
	struct FSavedPreferences
	{
		FSavedPreferences()
		{
			const ULevelEditorPlaySettings* PlaySettings = GetDefault<ULevelEditorPlaySettings>();
			PlaySettings->GetPlayNetMode(NetMode);
			PlaySettings->GetPlayNumberOfClients(NumClients);
			PlaySettings->GetRunUnderOneProcess(bRunUnderOneProcess);
			PlaySettings->GetServerPort(ServerPort);
			bLaunchSeparateServer = PlaySettings->bLaunchSeparateServer;
		}

		bool operator==(const FSavedPreferences& Other) const
		{
			return NetMode == Other.NetMode
				&& NumClients == Other.NumClients
				&& bRunUnderOneProcess == Other.bRunUnderOneProcess
				&& ServerPort == Other.ServerPort
				&& bLaunchSeparateServer == Other.bLaunchSeparateServer;
		}

		EPlayNetMode NetMode = PIE_Standalone;
		int32 NumClients = 1;
		bool bRunUnderOneProcess = true;
		uint16 ServerPort = 0;
		bool bLaunchSeparateServer = false;
	};

	/** The settings GetPlaySettings returns, or null, after a test error, if it could not be called. Held strongly so they survive garbage collection during latent tests. */
	TStrongObjectPtr<ULevelEditorPlaySettings> CallGetPlaySettings(FAutomationTestBase& Test, ULevelEditorSubsystem& Subsystem)
	{
		FScriptCall Call(Test, &Subsystem, TEXT("GetPlaySettings"));
		Call.CallAndCaptureErrors();
		ULevelEditorPlaySettings** Result = Call.FindParam<ULevelEditorPlaySettings*>(TEXT("ReturnValue"));
		return TStrongObjectPtr<ULevelEditorPlaySettings>(Result ? *Result : nullptr);
	}

	/** The script errors EditorRequestBeginPlayWithSettings raised, or unset, after a test error, if it could not be called. */
	TOptional<FString> CallBeginPlayWithSettings(FAutomationTestBase& Test, ULevelEditorSubsystem& Subsystem, ULevelEditorPlaySettings* Settings)
	{
		FScriptCall Call(Test, &Subsystem, TEXT("EditorRequestBeginPlayWithSettings"));
		ULevelEditorPlaySettings** SettingsParam = Call.FindParam<ULevelEditorPlaySettings*>(TEXT("Settings"));
		if (!SettingsParam)
		{
			return TOptional<FString>();
		}

		*SettingsParam = Settings;
		return Call.CallAndCaptureErrors();
	}

	/** Sets PlayNumberOfClients without the clamping of SetPlayNumberOfClients, as set_editor_property with change notifies off would. */
	void SetRawNumberOfClients(FAutomationTestBase& Test, ULevelEditorPlaySettings& Settings, int32 NumClients)
	{
		const FIntProperty* Property = FindFProperty<FIntProperty>(ULevelEditorPlaySettings::StaticClass(), TEXT("PlayNumberOfClients"));
		if (!Property)
		{
			Test.AddError(TEXT("ULevelEditorPlaySettings has no int32 property named PlayNumberOfClients."));
			return;
		}
		Property->SetPropertyValue_InContainer(&Settings, NumClients);
	}

	bool HasActiveViewport()
	{
		FLevelEditorModule& LevelEditorModule = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
		return LevelEditorModule.GetFirstActiveViewport().IsValid();
	}

	/** Ends a running session and drops a request that has not started yet, so it cannot start during a later test. */
	void EndOrCancelSession()
	{
		if (GEditor->GetPlaySessionRequest().IsSet())
		{
			GEditor->CancelRequestPlaySession();
		}
		if (GEditor->IsPlayingSessionInEditor())
		{
			GEditor->RequestEndPlayMap();
		}
	}

	/** The PIE worlds that have begun play, not counting a hidden dedicated server, by net mode. */
	struct FPIEWorldCounts
	{
		int32 Total = 0;
		int32 Standalone = 0;
		int32 ListenServer = 0;
		int32 Client = 0;

		bool operator==(const FPIEWorldCounts& Other) const
		{
			return Total == Other.Total && Standalone == Other.Standalone && ListenServer == Other.ListenServer && Client == Other.Client;
		}

		FString ToString() const
		{
			return FString::Printf(TEXT("%d worlds (%d standalone, %d listen server, %d client)"), Total, Standalone, ListenServer, Client);
		}
	};

	FPIEWorldCounts CountPIEWorlds()
	{
		FPIEWorldCounts Counts;
		for (const FWorldContext& Context : GEditor->GetWorldContexts())
		{
			const UWorld* World = Context.World();
			if (Context.WorldType != EWorldType::PIE || Context.RunAsDedicated || !World || !World->HasBegunPlay())
			{
				continue;
			}

			++Counts.Total;
			switch (World->GetNetMode())
			{
			case NM_ListenServer:
				++Counts.ListenServer;
				break;
			case NM_Client:
				++Counts.Client;
				break;
			default:
				++Counts.Standalone;
				break;
			}
		}
		return Counts;
	}

	/** What CountPIEWorlds should report once a session started with Settings is running. */
	FPIEWorldCounts ExpectedPIEWorlds(const ULevelEditorPlaySettings& Settings)
	{
		EPlayNetMode NetMode = PIE_Standalone;
		Settings.GetPlayNetMode(NetMode);
		int32 NumClients = 1;
		Settings.GetPlayNumberOfClients(NumClients);

		FPIEWorldCounts Counts;
		Counts.Total = NumClients;
		switch (NetMode)
		{
		case PIE_ListenServer:
			// The first instance is the listen server and the others connect to it as clients.
			Counts.ListenServer = 1;
			Counts.Client = NumClients - 1;
			break;
		case PIE_Client:
			Counts.Client = NumClients;
			break;
		default:
			Counts.Standalone = NumClients;
			break;
		}
		return Counts;
	}

	/**
	 * Starts a session through EditorRequestBeginPlayWithSettings and checks it once it is running, then
	 * ends it. The request is only picked up on a later tick, so this has to be latent.
	 */
	class FBeginPlayWithSettingsCommand : public IAutomationLatentCommand
	{
	public:
		FBeginPlayWithSettingsCommand(FAutomationTestBase& InTest, TStrongObjectPtr<ULevelEditorPlaySettings> InSettings)
			: Test(InTest)
			, Settings(MoveTemp(InSettings))
		{
		}

		virtual ~FBeginPlayWithSettingsCommand() override
		{
			if (GEditor)
			{
				EndOrCancelSession();
			}
		}

		virtual bool Update() override
		{
			switch (Phase)
			{
			case EPhase::Request:
			{
				ULevelEditorSubsystem* Subsystem = GetSubsystem();
				if (!Subsystem)
				{
					Test.AddError(TEXT("Level editor subsystem is not available."));
					return true;
				}

				const TOptional<FString> Errors = CallBeginPlayWithSettings(Test, *Subsystem, Settings.Get());
				if (!Errors.IsSet())
				{
					return true;
				}
				if (!Errors->IsEmpty())
				{
					Test.AddError(FString::Printf(TEXT("EditorRequestBeginPlayWithSettings raised: %s"), **Errors));
					return true;
				}
				Phase = EPhase::WaitForStart;
				return false;
			}
			case EPhase::WaitForStart:
			{
				const FPIEWorldCounts Expected = ExpectedPIEWorlds(*Settings);
				if (CountPIEWorlds() == Expected)
				{
					Test.TestTrue(TEXT("Editor Preferences are unchanged by the session"), FSavedPreferences() == PreferencesBefore);
					BeginEnding();
					return false;
				}
				if (GetCurrentRunTime() > TimeoutSeconds)
				{
					Test.AddError(FString::Printf(TEXT("Expected %s but found %s after %.0f seconds."), *Expected.ToString(), *CountPIEWorlds().ToString(), TimeoutSeconds));
					BeginEnding();
				}
				return false;
			}
			case EPhase::WaitForEnd:
			default:
				if (!GEditor->IsPlayingSessionInEditor())
				{
					return true;
				}
				if (GetCurrentRunTime() - EndRequestedSeconds > TimeoutSeconds)
				{
					Test.AddError(FString::Printf(TEXT("The session did not end within %.0f seconds."), TimeoutSeconds));
					return true;
				}
				return false;
			}
		}

	private:
		enum class EPhase
		{
			Request,
			WaitForStart,
			WaitForEnd,
		};

		void BeginEnding()
		{
			EndOrCancelSession();
			EndRequestedSeconds = GetCurrentRunTime();
			Phase = EPhase::WaitForEnd;
		}

		static constexpr double TimeoutSeconds = 60.0;

		FAutomationTestBase& Test;
		double EndRequestedSeconds = 0.0;
		TStrongObjectPtr<ULevelEditorPlaySettings> Settings;
		FSavedPreferences PreferencesBefore;
		EPhase Phase = EPhase::Request;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelEditorSubsystemPlaySettingsReadBackTest,
	"Editor.LevelEditor.Subsystem.PlaySettingsReadBack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelEditorSubsystemPlaySettingsReadBackTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelEditor::PlaySettingsTests;

	ULevelEditorSubsystem* Subsystem = GetSubsystem();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}

	const FSavedPreferences Preferences;
	const TStrongObjectPtr<ULevelEditorPlaySettings> Settings = CallGetPlaySettings(*this, *Subsystem);
	if (!TestNotNull(TEXT("Settings"), Settings.Get()))
	{
		return false;
	}

	// A copy, so that scripts changing it leave the user's preferences alone.
	TestNotEqual(TEXT("Settings is not the Editor Preferences object"), static_cast<const UObject*>(Settings.Get()), static_cast<const UObject*>(GetDefault<ULevelEditorPlaySettings>()));
	TestEqual(TEXT("Settings is in the transient package"), Settings->GetOutermost(), GetTransientPackage());

	EPlayNetMode NetMode = PIE_Standalone;
	Settings->GetPlayNetMode(NetMode);
	int32 NumClients = 0;
	Settings->GetPlayNumberOfClients(NumClients);
	bool bRunUnderOneProcess = false;
	Settings->GetRunUnderOneProcess(bRunUnderOneProcess);
	uint16 ServerPort = 0;
	Settings->GetServerPort(ServerPort);

	TestEqual(TEXT("NetMode"), NetMode, Preferences.NetMode);
	TestEqual(TEXT("NumClients"), NumClients, Preferences.NumClients);
	TestEqual(TEXT("bRunUnderOneProcess"), bRunUnderOneProcess, Preferences.bRunUnderOneProcess);
	TestEqual(TEXT("bLaunchSeparateServer"), Settings->bLaunchSeparateServer, Preferences.bLaunchSeparateServer);
	TestEqual(TEXT("ServerPort"), ServerPort, Preferences.ServerPort);

	Settings->SetPlayNumberOfClients(Preferences.NumClients == 3 ? 2 : 3);
	TestTrue(TEXT("Editor Preferences are unchanged by changing the copy"), FSavedPreferences() == Preferences);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelEditorSubsystemPlaySettingsInvalidSettingsTest,
	"Editor.LevelEditor.Subsystem.PlaySettingsInvalidSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLevelEditorSubsystemPlaySettingsInvalidSettingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelEditor::PlaySettingsTests;

	ULevelEditorSubsystem* Subsystem = GetSubsystem();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}

	// If a regression lets a request through, drop it so it cannot start a session during a later test.
	ON_SCOPE_EXIT
	{
		EndOrCancelSession();
	};

	// Raising a script error also logs it as a LogScript warning, which the automation settings may
	// elevate to an error or suppress. A negative count ignores the message whether or not it is seen.
	AddExpectedMessagePlain(TEXT("EditorRequestBeginPlayWithSettings:"), EAutomationExpectedMessageFlags::Contains, -1);

	const FSavedPreferences PreferencesBefore;
	const TStrongObjectPtr<ULevelEditorPlaySettings> Valid = CallGetPlaySettings(*this, *Subsystem);
	if (!TestNotNull(TEXT("Settings"), Valid.Get()))
	{
		return false;
	}

	// The errors raised by a call, or none if it could not be made, which is already a test error.
	const auto ErrorsOf = [this, Subsystem](ULevelEditorPlaySettings* Settings)
	{
		return CallBeginPlayWithSettings(*this, *Subsystem, Settings).Get(FString());
	};

	const FString NumClientsError = FString::Printf(TEXT("PlayNumberOfClients must be between 1 and %d"), MAX_PIE_INSTANCES - 1);
	const FString ServerPortError(TEXT("ServerPort must be between 1 and 65535"));

	TestTrue(TEXT("Null settings raise"), ErrorsOf(nullptr).Contains(TEXT("Settings must not be None")));

	// SetPlayNumberOfClients clamps, so the invalid counts are written to the property directly.
	const TStrongObjectPtr<ULevelEditorPlaySettings> Settings(DuplicateObject(Valid.Get(), GetTransientPackage()));
	SetRawNumberOfClients(*this, *Settings, 0);
	TestTrue(TEXT("NumClients 0 raises"), ErrorsOf(Settings.Get()).Contains(NumClientsError));
	SetRawNumberOfClients(*this, *Settings, -1);
	TestTrue(TEXT("NumClients -1 raises"), ErrorsOf(Settings.Get()).Contains(NumClientsError));
	SetRawNumberOfClients(*this, *Settings, MAX_PIE_INSTANCES);
	TestTrue(TEXT("NumClients one above the maximum raises"), ErrorsOf(Settings.Get()).Contains(NumClientsError));

	Settings->SetPlayNumberOfClients(MAX_PIE_INSTANCES + 5);
	int32 ClampedNumClients = 0;
	Settings->GetPlayNumberOfClients(ClampedNumClients);
	TestEqual(TEXT("SetPlayNumberOfClients clamps to the maximum"), ClampedNumClients, MAX_PIE_INSTANCES - 1);

	Settings->SetPlayNumberOfClients(1);
	Settings->SetServerPort(0);
	TestTrue(TEXT("ServerPort 0 raises"), ErrorsOf(Settings.Get()).Contains(ServerPortError));

	// A valid request would start a session, so it can only be exercised here when it is going to be refused.
	if (!HasActiveViewport())
	{
		TestTrue(TEXT("Valid settings without an active level viewport raise"),
			ErrorsOf(Valid.Get()).Contains(TEXT("no active level viewport")));
	}

	TestFalse(TEXT("No session is requested"), GEditor->GetPlaySessionRequest().IsSet());
	TestFalse(TEXT("No session is running"), GEditor->IsPlayingSessionInEditor());
	TestTrue(TEXT("Editor Preferences are unchanged"), FSavedPreferences() == PreferencesBefore);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelEditorSubsystemRequestBeginPlayWithSettingsTest,
	"Editor.LevelEditor.Subsystem.RequestBeginPlayWithSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FLevelEditorSubsystemRequestBeginPlayWithSettingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::LevelEditor::PlaySettingsTests;

	ULevelEditorSubsystem* Subsystem = GetSubsystem();
	if (!TestNotNull(TEXT("Subsystem"), Subsystem))
	{
		return false;
	}
	if (!TestFalse(TEXT("No session is running before the test"), GEditor->IsPlayingSessionInEditor()))
	{
		return false;
	}
	if (!HasActiveViewport())
	{
		AddWarning(TEXT("Skipped: there is no active level viewport to play in."));
		return true;
	}

	// Where RemoteSession and NetworkServiceDiscovery are enabled, starting PIE registers an mDNS service
	// and ending PIE soon after cancels the pending registration, which is logged as an error. A negative
	// count ignores any number of occurrences, including none, as one is logged per network adapter and
	// none where those plugins are off.
	AddExpectedError(TEXT("LogNetworkServiceDiscovery: Windows: Registration failed"), EAutomationExpectedErrorFlags::Contains, -1);

	// NumClients differs from the saved value so it cannot pass by accident, and the session's net modes
	// show whether NetMode was applied: one listen server and the rest clients, not standalone.
	TStrongObjectPtr<ULevelEditorPlaySettings> Settings = CallGetPlaySettings(*this, *Subsystem);
	if (!TestNotNull(TEXT("Settings"), Settings.Get()))
	{
		return false;
	}

	int32 SavedNumClients = 1;
	Settings->GetPlayNumberOfClients(SavedNumClients);
	Settings->SetPlayNetMode(PIE_ListenServer);
	Settings->SetRunUnderOneProcess(true);
	Settings->bLaunchSeparateServer = false;
	Settings->SetPlayNumberOfClients(SavedNumClients == 3 ? 2 : 3);

	ADD_LATENT_AUTOMATION_COMMAND(FBeginPlayWithSettingsCommand(*this, MoveTemp(Settings)));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
