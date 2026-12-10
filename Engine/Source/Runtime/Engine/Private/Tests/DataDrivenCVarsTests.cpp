// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Algo/Reverse.h"
#include "DataDrivenCVars/DataDrivenCVars.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Tests/DataDrivenCVarsTestObjects.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataDrivenCVarsTestObjects)

#if WITH_DEV_AUTOMATION_TESTS

/**
 * Tests for UDataDrivenConsoleVariableSettings.
 *
 * The settings class only registers cvars from its class default object, so every test drives the CDO. The
 * FFixture below snapshots the CDO's CVarsArray, keeps the project's own entries alive while a test runs, and
 * restores everything on destruction.
 *
 * Every scenario runs once per refresh path that can rebuild the cvars from CVarsArray:
 *  - EditChange: the settings editor (PreEditChange / PostEditChangeProperty), editor builds only.
 *  - ConfigReload: what mounting a plugin with config does (UObject::LoadConfig with LCPF_ReloadingConfigData).
 */
namespace DataDrivenCVarsTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;

	namespace Names
	{
		constexpr const TCHAR* IntName = TEXT("DataDrivenCVarTests.Int");
		constexpr const TCHAR* BoolName = TEXT("DataDrivenCVarTests.Bool");
		constexpr const TCHAR* FloatName = TEXT("DataDrivenCVarTests.Float");
		constexpr const TCHAR* ExtraName = TEXT("DataDrivenCVarTests.Extra");
		constexpr const TCHAR* RenamedName = TEXT("DataDrivenCVarTests.Renamed");
	}

	namespace Values
	{
		constexpr int32 DefaultInt = 5;
		constexpr int32 OverrideInt = 42;
		constexpr bool bDefaultBool = false;
		constexpr bool bOverrideBool = true;
		constexpr float DefaultFloat = 1.5f;
		constexpr float OverrideFloat = 99.5f;
	}

	/** Indices of the entries created by FFixture::RegisterBaseline */
	constexpr int32 IntIndex = 0;
	constexpr int32 BoolIndex = 1;
	constexpr int32 FloatIndex = 2;
	constexpr int32 NumBaselineEntries = 3;

	const TCHAR* const BaselineNames[NumBaselineEntries] = { Names::IntName, Names::BoolName, Names::FloatName };

	const TCHAR* const AllTestCVarNames[] = { Names::IntName, Names::BoolName, Names::FloatName, Names::ExtraName, Names::RenamedName };

	FDataDrivenConsoleVariable MakeIntCVar(const TCHAR* Name, int32 DefaultValue, const TCHAR* ToolTip = TEXT("Int tooltip"))
	{
		FDataDrivenConsoleVariable CVar;
		CVar.Name = Name;
#if DATADRIVENCVAR_WITH_TOOLTIPS
		CVar.ToolTip = ToolTip;
#endif
		CVar.Type = FDataDrivenCVarType::CVarInt;
		CVar.DefaultValueInt = DefaultValue;
		return CVar;
	}

	FDataDrivenConsoleVariable MakeBoolCVar(const TCHAR* Name, bool bDefaultValue, const TCHAR* ToolTip = TEXT("Bool tooltip"))
	{
		FDataDrivenConsoleVariable CVar;
		CVar.Name = Name;
#if DATADRIVENCVAR_WITH_TOOLTIPS
		CVar.ToolTip = ToolTip;
#endif
		CVar.Type = FDataDrivenCVarType::CVarBool;
		CVar.DefaultValueBool = bDefaultValue;
		return CVar;
	}

	FDataDrivenConsoleVariable MakeFloatCVar(const TCHAR* Name, float DefaultValue, const TCHAR* ToolTip = TEXT("Float tooltip"))
	{
		FDataDrivenConsoleVariable CVar;
		CVar.Name = Name;
#if DATADRIVENCVAR_WITH_TOOLTIPS
		CVar.ToolTip = ToolTip;
#endif
		CVar.Type = FDataDrivenCVarType::CVarFloat;
		CVar.DefaultValueFloat = DefaultValue;
		return CVar;
	}

	enum class ERefreshMethod : uint8
	{
#if WITH_EDITOR
		/** Property edit in the settings editor: PreEditChange followed by PostEditChangeProperty */
		EditChange,
#endif
		/** A plugin's config being mounted: UObject::LoadConfig with LCPF_ReloadingConfigData on the CDO */
		ConfigReload
	};

	const TCHAR* GetRefreshMethodName(ERefreshMethod Method)
	{
		switch (Method)
		{
#if WITH_EDITOR
			case ERefreshMethod::EditChange:
			{
				return TEXT("EditChange");
			}
#endif
			case ERefreshMethod::ConfigReload:
			{
				return TEXT("ConfigReload");
			}
		}

		return TEXT("Unknown");
	}

	template <typename FunctionType>
	void ForEachRefreshMethod(FunctionType&& Function)
	{
#if WITH_EDITOR
		Function(ERefreshMethod::EditChange);
#endif
		Function(ERefreshMethod::ConfigReload);
	}

	UDataDrivenCVarEngineSubsystem* GetCVarSubsystem()
	{
		return GEngine ? GEngine->GetEngineSubsystem<UDataDrivenCVarEngineSubsystem>() : nullptr;
	}

	/** Binds a UDataDrivenCVarsTestListener to the subsystem delegate for as long as it lives */
	class FDelegateRecorder
	{
	public:
		explicit FDelegateRecorder(UDataDrivenCVarEngineSubsystem& InSubsystem)
			: Subsystem(InSubsystem)
			, Listener(NewObject<UDataDrivenCVarsTestListener>(GetTransientPackage()))
		{
			Subsystem.OnDataDrivenCVarDelegate.AddDynamic(Listener.Get(), &UDataDrivenCVarsTestListener::OnDataDrivenCVarChanged);
		}

		~FDelegateRecorder()
		{
			Subsystem.OnDataDrivenCVarDelegate.RemoveAll(Listener.Get());
		}

		int32 GetTotalCount() const
		{
			return Listener->ChangedCVarNames.Num();
		}

		int32 GetCount(const TCHAR* CVarName) const
		{
			int32 Count = 0;
			for (const FString& ChangedName : Listener->ChangedCVarNames)
			{
				if (ChangedName.Equals(CVarName, ESearchCase::IgnoreCase))
				{
					++Count;
				}
			}
			return Count;
		}

	private:
		UDataDrivenCVarEngineSubsystem& Subsystem;
		TStrongObjectPtr<UDataDrivenCVarsTestListener> Listener;
	};

	/**
	 * Owns the CDO state for one test run. SetCVars() rebuilds the cvars through the selected refresh path, always
	 * keeping the entries the project had before the test so those cvars are untouched by the test.
	 */
	class FFixture
	{
	public:
		FFixture(FAutomationTestBase& InTest, ERefreshMethod InMethod)
			: Test(InTest)
			, Method(InMethod)
			, Settings(GetMutableDefault<UDataDrivenConsoleVariableSettings>())
			, CVarsProperty(FindFProperty<FArrayProperty>(UDataDrivenConsoleVariableSettings::StaticClass(), TEXT("CVarsArray")))
		{
			check(CVarsProperty);
			const FStructProperty* InnerProperty = CastField<FStructProperty>(CVarsProperty->Inner);
			check(InnerProperty && InnerProperty->Struct == FDataDrivenConsoleVariable::StaticStruct());

			OriginalCVars = GetCVarsArray();
			ResetTestCVars();

			// Refreshing the default of an overridden cvar is rejected by the console manager because the
			// override has a higher priority, which logs a warning. That rejection is the behavior being tested.
			Test.AddExpectedMessagePlain(TEXT("was ignored as it is lower priority"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		}

		~FFixture()
		{
			ResetTestCVars();
		}

		UE_NONCOPYABLE(FFixture);

		FProperty* GetCVarsProperty() const
		{
			return CVarsProperty;
		}

		/** Replaces the test entries and refreshes. The project's own entries are preserved in front of them. */
		void SetCVars(const TArray<FDataDrivenConsoleVariable>& TestCVars)
		{
			TArray<FDataDrivenConsoleVariable> NewCVars = OriginalCVars;
			NewCVars.Append(TestCVars);

			switch (Method)
			{
#if WITH_EDITOR
				case ERefreshMethod::EditChange:
				{
					// The overrides on the settings class are protected, so go through UObject like the editor does
					UObject* SettingsObject = Settings;
					SettingsObject->PreEditChange(CVarsProperty);
					GetCVarsArray() = NewCVars;
					FPropertyChangedEvent ChangedEvent(CVarsProperty, EPropertyChangeType::ValueSet);
					SettingsObject->PostEditChangeProperty(ChangedEvent);
					break;
				}
#endif
				case ERefreshMethod::ConfigReload:
				{
					LoadCVarsFromConfig(NewCVars);
					break;
				}
			}
		}

		/** Registers the Int, Bool and Float baseline entries and returns them so a test can edit and re-apply them */
		void RegisterBaseline(TArray<FDataDrivenConsoleVariable>& OutCVars)
		{
			ResetTestCVars();

			OutCVars.Reset();
			OutCVars.Add(MakeIntCVar(Names::IntName, Values::DefaultInt));
			OutCVars.Add(MakeBoolCVar(Names::BoolName, Values::bDefaultBool));
			OutCVars.Add(MakeFloatCVar(Names::FloatName, Values::DefaultFloat));
			SetCVars(OutCVars);
		}

		/** Sets all baseline cvars above the priority a data driven default is applied with, like a user would from the console */
		void ApplyBaselineOverrides()
		{
			IConsoleVariable* IntCVar = FindRequiredCVar(Names::IntName);
			IConsoleVariable* BoolCVar = FindRequiredCVar(Names::BoolName);
			IConsoleVariable* FloatCVar = FindRequiredCVar(Names::FloatName);
			if (IntCVar && BoolCVar && FloatCVar)
			{
				IntCVar->Set(Values::OverrideInt, ECVF_SetByConsole);
				BoolCVar->Set(Values::bOverrideBool, ECVF_SetByConsole);
				FloatCVar->Set(Values::OverrideFloat, ECVF_SetByConsole);
			}
		}

		IConsoleVariable* FindCVar(const TCHAR* Name) const
		{
			return IConsoleManager::Get().FindConsoleVariable(Name, false);
		}

		IConsoleVariable* FindRequiredCVar(const TCHAR* Name) const
		{
			IConsoleVariable* CVar = FindCVar(Name);
			Test.TestNotNull(*Describe(FString::Printf(TEXT("'%s' is registered"), Name), TEXT("lookup")), CVar);
			return CVar;
		}

		bool ExpectInt(const TCHAR* Name, int32 ExpectedValue, const FString& Context) const
		{
			IConsoleVariable* CVar = FindRequiredCVar(Name);
			if (!CVar)
			{
				return false;
			}

			const FString What = FString::Printf(TEXT("'%s'"), Name);
			bool bResult = Test.TestTrue(*Describe(What + TEXT(" is an int cvar"), Context), CVar->IsVariableInt());
			bResult &= Test.TestEqual(*Describe(What + TEXT(" value"), Context), CVar->GetInt(), ExpectedValue);
			return bResult;
		}

		bool ExpectBool(const TCHAR* Name, bool bExpectedValue, const FString& Context) const
		{
			IConsoleVariable* CVar = FindRequiredCVar(Name);
			if (!CVar)
			{
				return false;
			}

			const FString What = FString::Printf(TEXT("'%s'"), Name);
			bool bResult = Test.TestTrue(*Describe(What + TEXT(" is a bool cvar"), Context), CVar->IsVariableBool());
			bResult &= Test.TestEqual(*Describe(What + TEXT(" value"), Context), CVar->GetBool(), bExpectedValue);
			return bResult;
		}

		bool ExpectFloat(const TCHAR* Name, float ExpectedValue, const FString& Context) const
		{
			IConsoleVariable* CVar = FindRequiredCVar(Name);
			if (!CVar)
			{
				return false;
			}

			const FString What = FString::Printf(TEXT("'%s'"), Name);
			bool bResult = Test.TestTrue(*Describe(What + TEXT(" is a float cvar"), Context), CVar->IsVariableFloat());
			bResult &= Test.TestEqual(*Describe(What + TEXT(" value"), Context), CVar->GetFloat(), ExpectedValue, UE_KINDA_SMALL_NUMBER);
			return bResult;
		}

		void ExpectHelp(const TCHAR* Name, const TCHAR* ExpectedToolTip, const FString& Context) const
		{
#if DATADRIVENCVAR_WITH_TOOLTIPS
			if (IConsoleVariable* CVar = FindRequiredCVar(Name))
			{
				Test.TestEqual(*Describe(FString::Printf(TEXT("'%s' tooltip"), Name), Context), FString(CVar->GetHelp()), FString(ExpectedToolTip));
			}
#endif
		}

		void ExpectUnregistered(const TCHAR* Name, const FString& Context) const
		{
			Test.TestNull(*Describe(FString::Printf(TEXT("'%s' is not registered"), Name), Context), FindCVar(Name));
		}

		void ExpectSameCVar(const TCHAR* Name, const IConsoleVariable* Expected, const FString& Context) const
		{
			Test.TestTrue(*Describe(FString::Printf(TEXT("'%s' kept its registration"), Name), Context), Expected != nullptr && FindCVar(Name) == Expected);
		}

		/**
		 * Checks one baseline entry (Int, Bool or Float, by index) against either its default or its console override.
		 * NameOverride is for entries that were renamed.
		 */
		void ExpectBaselineEntry(int32 Index, bool bOverridden, const FString& Context, const TCHAR* NameOverride = nullptr) const
		{
			const TCHAR* Name = NameOverride ? NameOverride : BaselineNames[Index];
			switch (Index)
			{
				case IntIndex:
				{
					ExpectInt(Name, bOverridden ? Values::OverrideInt : Values::DefaultInt, Context);
					break;
				}
				case BoolIndex:
				{
					ExpectBool(Name, bOverridden ? Values::bOverrideBool : Values::bDefaultBool, Context);
					break;
				}
				case FloatIndex:
				{
					ExpectFloat(Name, bOverridden ? Values::OverrideFloat : Values::DefaultFloat, Context);
					break;
				}
			}
		}

		void ExpectAllBaselineEntries(bool bOverridden, const FString& Context) const
		{
			for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
			{
				ExpectBaselineEntry(Index, bOverridden, Context);
			}
		}

	private:
		/**
		 * Unregisters every test cvar and then forgets its state. The data driven settings unregister cvars with
		 * bKeepState set, so the console manager would otherwise hand a stale value, type and flags to whichever
		 * test registers the same name next.
		 */
		void ResetTestCVars()
		{
			SetCVars({});

			IConsoleManager& ConsoleManager = IConsoleManager::Get();
			for (const TCHAR* Name : AllTestCVarNames)
			{
				ConsoleManager.UnregisterConsoleObject(Name, false);
			}
		}

		FString Describe(const FString& What, const FString& Context) const
		{
			return FString::Printf(TEXT("[%s] %s (%s)"), GetRefreshMethodName(Method), *What, *Context);
		}

		TArray<FDataDrivenConsoleVariable>& GetCVarsArray() const
		{
			return *CVarsProperty->ContainerPtrToValuePtr<TArray<FDataDrivenConsoleVariable>>(Settings);
		}

		/**
		 * Loads the array through the real UObject::LoadConfig path from a private in-memory ini, which leaves GConfig
		 * untouched. This is the same call that runs on a CDO when a plugin's config gets mounted.
		 */
		void LoadCVarsFromConfig(const TArray<FDataDrivenConsoleVariable>& NewCVars) const
		{
			const UEnum* TypeEnum = StaticEnum<FDataDrivenCVarType>();

			FString IniContents = FString::Printf(TEXT("[%s]\n"), *UDataDrivenConsoleVariableSettings::StaticClass()->GetPathName());
			if (NewCVars.IsEmpty())
			{
				// Without this an absent key leaves the array alone instead of clearing it
				IniContents += TEXT("^CVarsArray=Empty\n");
			}

			for (const FDataDrivenConsoleVariable& CVar : NewCVars)
			{
				IniContents += FString::Printf(
					TEXT("+CVarsArray=(Name=\"%s\",ToolTip=\"%s\",Type=%s,DefaultValueBool=%s,DefaultValueInt=%d,DefaultValueFloat=%f)\n"),
					*CVar.Name.ToString(),
					*CVar.GetToolTip(),
					*TypeEnum->GetNameStringByValue(static_cast<int64>(CVar.Type)),
					CVar.DefaultValueBool ? TEXT("True") : TEXT("False"),
					CVar.DefaultValueInt,
					CVar.DefaultValueFloat);
			}

			FConfigFile ConfigFile;
			ConfigFile.CombineFromBuffer(IniContents, TEXT("DataDrivenCVarsTests"));

			UObject::FLoadConfigParams LoadParams;
			LoadParams.OverrideFile_NoThreadSafety = &ConfigFile;
			LoadParams.PropagationFlags = UE::LCPF_ReloadingConfigData | UE::LCPF_ReadParentSections;
			Settings->LoadConfig(LoadParams);
		}

		FAutomationTestBase& Test;
		const ERefreshMethod Method;
		UDataDrivenConsoleVariableSettings* Settings;
		FArrayProperty* CVarsProperty;
		TArray<FDataDrivenConsoleVariable> OriginalCVars;
	};

#define DATA_DRIVEN_CVARS_TEST(ClassName, PrettyName) \
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(ClassName, "System.Engine.DataDrivenCVars." PrettyName, TestFlags) \
	bool ClassName::RunTest(const FString& Parameters)

	FString MakeLabel(ERefreshMethod Method, const FString& What)
	{
		return FString::Printf(TEXT("[%s] %s"), GetRefreshMethodName(Method), *What);
	}

	// ---------------------------------------------------------------------------------------------------------
	// Registration
	// ---------------------------------------------------------------------------------------------------------

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsRegistersAllTypesTest, "Registration.AllTypes")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);

			auto ExpectOnlyType = [this, &Fixture, Method](const TCHAR* Name, FDataDrivenCVarType Type, const TCHAR* ExpectedToolTip)
			{
				IConsoleVariable* CVar = Fixture.FindRequiredCVar(Name);
				if (!CVar)
				{
					return;
				}

				TestEqual(*MakeLabel(Method, FString::Printf(TEXT("'%s' IsVariableInt"), Name)), CVar->IsVariableInt(), Type == FDataDrivenCVarType::CVarInt);
				TestEqual(*MakeLabel(Method, FString::Printf(TEXT("'%s' IsVariableBool"), Name)), CVar->IsVariableBool(), Type == FDataDrivenCVarType::CVarBool);
				TestEqual(*MakeLabel(Method, FString::Printf(TEXT("'%s' IsVariableFloat"), Name)), CVar->IsVariableFloat(), Type == FDataDrivenCVarType::CVarFloat);
				TestTrue(*MakeLabel(Method, FString::Printf(TEXT("'%s' is registered as a scalability cvar"), Name)), (static_cast<uint32>(CVar->GetFlags()) & ECVF_Scalability) != 0);
				Fixture.ExpectHelp(Name, ExpectedToolTip, TEXT("registration"));
			};

			ExpectOnlyType(Names::IntName, FDataDrivenCVarType::CVarInt, TEXT("Int tooltip"));
			ExpectOnlyType(Names::BoolName, FDataDrivenCVarType::CVarBool, TEXT("Bool tooltip"));
			ExpectOnlyType(Names::FloatName, FDataDrivenCVarType::CVarFloat, TEXT("Float tooltip"));

			Fixture.ExpectAllBaselineEntries(false, TEXT("registered with the default values"));
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsRegistersNonDefaultValuesTest, "Registration.NonDefaultValues")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			CVars.Add(MakeIntCVar(Names::IntName, -17));
			CVars.Add(MakeBoolCVar(Names::BoolName, true));
			CVars.Add(MakeFloatCVar(Names::FloatName, -0.25f));
			Fixture.SetCVars(CVars);

			Fixture.ExpectInt(Names::IntName, -17, TEXT("non-default int"));
			Fixture.ExpectBool(Names::BoolName, true, TEXT("non-default bool"));
			Fixture.ExpectFloat(Names::FloatName, -0.25f, TEXT("non-default float"));
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsIgnoresNonDefaultObjectsTest, "Registration.NonDefaultObjectsAreIgnored")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			Fixture.ApplyBaselineOverrides();
			IConsoleVariable* IntCVar = Fixture.FindCVar(Names::IntName);

			// Only the CDO owns the cvars. A regular instance must not register, unregister or rebuild anything.
			UDataDrivenConsoleVariableSettings* Instance = NewObject<UDataDrivenConsoleVariableSettings>(GetTransientPackage());
			if (TestNotNull(*MakeLabel(Method, TEXT("settings instance")), Instance))
			{
#if WITH_EDITOR
				UObject* InstanceObject = Instance;
				InstanceObject->PreEditChange(Fixture.GetCVarsProperty());
				FPropertyChangedEvent ChangedEvent(Fixture.GetCVarsProperty(), EPropertyChangeType::ValueSet);
				InstanceObject->PostEditChangeProperty(ChangedEvent);
#endif
				Instance->MarkAsGarbage();
			}

			Fixture.ExpectAllBaselineEntries(true, TEXT("after creating and editing a non-default instance"));
			Fixture.ExpectSameCVar(Names::IntName, IntCVar, TEXT("after creating and editing a non-default instance"));
		});

		return true;
	}

	// ---------------------------------------------------------------------------------------------------------
	// OnDataDrivenCVarDelegate
	// ---------------------------------------------------------------------------------------------------------

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsDelegateFiresOnChangeTest, "Delegate.FiresWithCVarNameOnValueChange")
	{
		UDataDrivenCVarEngineSubsystem* Subsystem = GetCVarSubsystem();
		if (!TestNotNull(TEXT("UDataDrivenCVarEngineSubsystem"), Subsystem))
		{
			return false;
		}

		ForEachRefreshMethod([this, Subsystem](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);

			IConsoleVariable* IntCVar = Fixture.FindRequiredCVar(Names::IntName);
			IConsoleVariable* BoolCVar = Fixture.FindRequiredCVar(Names::BoolName);
			IConsoleVariable* FloatCVar = Fixture.FindRequiredCVar(Names::FloatName);
			if (!IntCVar || !BoolCVar || !FloatCVar)
			{
				return;
			}

			FDelegateRecorder Recorder(*Subsystem);

			IntCVar->Set(Values::OverrideInt, ECVF_SetByConsole);
			TestEqual(*MakeLabel(Method, TEXT("int change is broadcast with its name")), Recorder.GetCount(Names::IntName), 1);
			TestEqual(*MakeLabel(Method, TEXT("only the int cvar was broadcast")), Recorder.GetTotalCount(), 1);

			BoolCVar->Set(Values::bOverrideBool, ECVF_SetByConsole);
			TestEqual(*MakeLabel(Method, TEXT("bool change is broadcast with its name")), Recorder.GetCount(Names::BoolName), 1);
			TestEqual(*MakeLabel(Method, TEXT("int and bool were broadcast")), Recorder.GetTotalCount(), 2);

			FloatCVar->Set(Values::OverrideFloat, ECVF_SetByConsole);
			TestEqual(*MakeLabel(Method, TEXT("float change is broadcast with its name")), Recorder.GetCount(Names::FloatName), 1);
			TestEqual(*MakeLabel(Method, TEXT("every cvar was broadcast exactly once")), Recorder.GetTotalCount(), 3);
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsDelegateIgnoresRegistrationTest, "Delegate.NotFiredWhenCVarsAreFirstRegistered")
	{
		UDataDrivenCVarEngineSubsystem* Subsystem = GetCVarSubsystem();
		if (!TestNotNull(TEXT("UDataDrivenCVarEngineSubsystem"), Subsystem))
		{
			return false;
		}

		ForEachRefreshMethod([this, Subsystem](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);
			FDelegateRecorder Recorder(*Subsystem);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			for (const TCHAR* Name : BaselineNames)
			{
				TestEqual(*MakeLabel(Method, FString::Printf(TEXT("registering '%s' does not broadcast"), Name)), Recorder.GetCount(Name), 0);
			}

			// Existing cvars are refreshed, but a cvar that is new to the array must still stay silent
			CVars.Add(MakeIntCVar(Names::ExtraName, 11));
			Fixture.SetCVars(CVars);
			TestEqual(*MakeLabel(Method, TEXT("a newly added cvar does not broadcast")), Recorder.GetCount(Names::ExtraName), 0);
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsDelegateFiresOnDefaultChangeTest, "Delegate.FiresWhenDefaultChangesValue")
	{
		UDataDrivenCVarEngineSubsystem* Subsystem = GetCVarSubsystem();
		if (!TestNotNull(TEXT("UDataDrivenCVarEngineSubsystem"), Subsystem))
		{
			return false;
		}

		ForEachRefreshMethod([this, Subsystem](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);

			FDelegateRecorder Recorder(*Subsystem);

			CVars[IntIndex].DefaultValueInt = 6;
			CVars[BoolIndex].DefaultValueBool = true;
			CVars[FloatIndex].DefaultValueFloat = 2.5f;
			Fixture.SetCVars(CVars);

			TestEqual(*MakeLabel(Method, TEXT("int default change is broadcast once")), Recorder.GetCount(Names::IntName), 1);
			TestEqual(*MakeLabel(Method, TEXT("bool default change is broadcast once")), Recorder.GetCount(Names::BoolName), 1);
			TestEqual(*MakeLabel(Method, TEXT("float default change is broadcast once")), Recorder.GetCount(Names::FloatName), 1);

			Fixture.ExpectInt(Names::IntName, 6, TEXT("new int default applied"));
			Fixture.ExpectBool(Names::BoolName, true, TEXT("new bool default applied"));
			Fixture.ExpectFloat(Names::FloatName, 2.5f, TEXT("new float default applied"));
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsDelegateSilentForOverriddenTest, "Delegate.NotFiredWhenOverrideBlocksDefaultChange")
	{
		UDataDrivenCVarEngineSubsystem* Subsystem = GetCVarSubsystem();
		if (!TestNotNull(TEXT("UDataDrivenCVarEngineSubsystem"), Subsystem))
		{
			return false;
		}

		ForEachRefreshMethod([this, Subsystem](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			Fixture.ApplyBaselineOverrides();

			FDelegateRecorder Recorder(*Subsystem);

			// The values do not change because the overrides outrank the data driven default, so nobody should hear about it
			CVars[IntIndex].DefaultValueInt = 6;
			CVars[BoolIndex].DefaultValueBool = true;
			CVars[FloatIndex].DefaultValueFloat = 2.5f;
			Fixture.SetCVars(CVars);

			for (const TCHAR* Name : BaselineNames)
			{
				TestEqual(*MakeLabel(Method, FString::Printf(TEXT("'%s' does not broadcast when its value did not change"), Name)), Recorder.GetCount(Name), 0);
			}
			Fixture.ExpectAllBaselineEntries(true, TEXT("overrides survive the default change"));
		});

		return true;
	}

#if DATADRIVENCVAR_WITH_TOOLTIPS
	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsDelegateSurvivesRefreshTest, "Delegate.StillFiresAfterRefresh")
	{
		UDataDrivenCVarEngineSubsystem* Subsystem = GetCVarSubsystem();
		if (!TestNotNull(TEXT("UDataDrivenCVarEngineSubsystem"), Subsystem))
		{
			return false;
		}

		ForEachRefreshMethod([this, Subsystem](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);

			// The int cvar is torn down and re-registered, the bool cvar is reused as is
			CVars[IntIndex].ToolTip += TEXT(" edited");
			Fixture.SetCVars(CVars);

			IConsoleVariable* IntCVar = Fixture.FindRequiredCVar(Names::IntName);
			IConsoleVariable* BoolCVar = Fixture.FindRequiredCVar(Names::BoolName);
			if (!IntCVar || !BoolCVar)
			{
				return;
			}

			FDelegateRecorder Recorder(*Subsystem);

			IntCVar->Set(Values::OverrideInt, ECVF_SetByConsole);
			TestEqual(*MakeLabel(Method, TEXT("re-registered cvar still broadcasts")), Recorder.GetCount(Names::IntName), 1);

			BoolCVar->Set(Values::bOverrideBool, ECVF_SetByConsole);
			TestEqual(*MakeLabel(Method, TEXT("reused cvar still broadcasts")), Recorder.GetCount(Names::BoolName), 1);
		});

		return true;
	}

	// ---------------------------------------------------------------------------------------------------------
	// Refreshing after CVarsArray changes: what is re-registered
	// ---------------------------------------------------------------------------------------------------------

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsToolTipEditTest, "Refresh.ToolTipEditUpdatesHelpAndKeepsValues")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
			{
				FFixture Fixture(*this, Method);

				for (int32 EditedIndex = 0; EditedIndex < NumBaselineEntries; ++EditedIndex)
				{
					TArray<FDataDrivenConsoleVariable> CVars;
					Fixture.RegisterBaseline(CVars);
					Fixture.ApplyBaselineOverrides();

					CVars[EditedIndex].ToolTip += TEXT(" edited");
					Fixture.SetCVars(CVars);

					Fixture.ExpectHelp(BaselineNames[EditedIndex], *CVars[EditedIndex].ToolTip, TEXT("edited tooltip is applied"));

					// The console manager revives the unregistered cvar rather than creating a new one, so the value is kept
					for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
					{
						const FString Context = FString::Printf(TEXT("tooltip of entry %d edited, checking entry %d"), EditedIndex, Index);
						Fixture.ExpectBaselineEntry(Index, true, Context);
					}
				}
			});

		return true;
	}
#endif

	// ---------------------------------------------------------------------------------------------------------
	// Refreshing after CVarsArray changes: what is preserved
	// ---------------------------------------------------------------------------------------------------------

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsUnchangedRefreshTest, "Refresh.UnchangedArrayPreservesOverrides")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			Fixture.ApplyBaselineOverrides();

			IConsoleVariable* Registered[NumBaselineEntries];
			for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
			{
				Registered[Index] = Fixture.FindCVar(BaselineNames[Index]);
			}

			// Plugins mounting unrelated config refreshes the array over and over without changing it
			for (int32 Refresh = 0; Refresh < 2; ++Refresh)
			{
				Fixture.SetCVars(CVars);

				const FString Context = FString::Printf(TEXT("refresh %d with identical data"), Refresh + 1);
				Fixture.ExpectAllBaselineEntries(true, Context);
				for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
				{
					Fixture.ExpectSameCVar(BaselineNames[Index], Registered[Index], Context);
				}
			}
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsDefaultEditOverriddenTest, "Refresh.DefaultValueEditKeepsOverrideAndUpdatesDefault")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			Fixture.ApplyBaselineOverrides();

			IConsoleVariable* IntCVar = Fixture.FindRequiredCVar(Names::IntName);
			IConsoleVariable* BoolCVar = Fixture.FindRequiredCVar(Names::BoolName);
			IConsoleVariable* FloatCVar = Fixture.FindRequiredCVar(Names::FloatName);
			if (!IntCVar || !BoolCVar || !FloatCVar)
			{
				return;
			}

			CVars[IntIndex].DefaultValueInt = 6;
			CVars[BoolIndex].DefaultValueBool = true;
			CVars[FloatIndex].DefaultValueFloat = 2.5f;
			Fixture.SetCVars(CVars);

			Fixture.ExpectAllBaselineEntries(true, TEXT("overrides survive a default value edit"));
			Fixture.ExpectSameCVar(Names::IntName, IntCVar, TEXT("default value edit"));
			Fixture.ExpectSameCVar(Names::BoolName, BoolCVar, TEXT("default value edit"));
			Fixture.ExpectSameCVar(Names::FloatName, FloatCVar, TEXT("default value edit"));

			// Dropping the overrides must reveal the edited defaults, proving they were recorded underneath
			IntCVar->Unset(ECVF_SetByConsole);
			BoolCVar->Unset(ECVF_SetByConsole);
			FloatCVar->Unset(ECVF_SetByConsole);
			Fixture.ExpectInt(Names::IntName, 6, TEXT("override removed after default edit"));
			Fixture.ExpectBool(Names::BoolName, true, TEXT("override removed after default edit"));
			Fixture.ExpectFloat(Names::FloatName, 2.5f, TEXT("override removed after default edit"));
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsDefaultEditNotOverriddenTest, "Refresh.DefaultValueEditUpdatesUnmodifiedValue")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);

			IConsoleVariable* IntCVar = Fixture.FindCVar(Names::IntName);
			IConsoleVariable* BoolCVar = Fixture.FindCVar(Names::BoolName);
			IConsoleVariable* FloatCVar = Fixture.FindCVar(Names::FloatName);

			CVars[IntIndex].DefaultValueInt = 6;
			CVars[BoolIndex].DefaultValueBool = true;
			CVars[FloatIndex].DefaultValueFloat = 2.5f;
			Fixture.SetCVars(CVars);

			Fixture.ExpectInt(Names::IntName, 6, TEXT("unmodified int follows its default"));
			Fixture.ExpectBool(Names::BoolName, true, TEXT("unmodified bool follows its default"));
			Fixture.ExpectFloat(Names::FloatName, 2.5f, TEXT("unmodified float follows its default"));
			Fixture.ExpectSameCVar(Names::IntName, IntCVar, TEXT("default value edit"));
			Fixture.ExpectSameCVar(Names::BoolName, BoolCVar, TEXT("default value edit"));
			Fixture.ExpectSameCVar(Names::FloatName, FloatCVar, TEXT("default value edit"));
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsInactiveDefaultEditTest, "Refresh.EditingInactiveDefaultsPreservesOverrides")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			Fixture.ApplyBaselineOverrides();

			IConsoleVariable* IntCVar = Fixture.FindCVar(Names::IntName);
			IConsoleVariable* BoolCVar = Fixture.FindCVar(Names::BoolName);
			IConsoleVariable* FloatCVar = Fixture.FindCVar(Names::FloatName);

			// Each entry only uses the default that matches its Type, the other two are hidden in the editor
			CVars[IntIndex].DefaultValueBool = true;
			CVars[IntIndex].DefaultValueFloat = 77.0f;
			CVars[BoolIndex].DefaultValueInt = 9;
			CVars[BoolIndex].DefaultValueFloat = 77.0f;
			CVars[FloatIndex].DefaultValueInt = 9;
			CVars[FloatIndex].DefaultValueBool = true;
			Fixture.SetCVars(CVars);

			Fixture.ExpectAllBaselineEntries(true, TEXT("overrides survive edits to unused defaults"));
			Fixture.ExpectSameCVar(Names::IntName, IntCVar, TEXT("inactive default edit"));
			Fixture.ExpectSameCVar(Names::BoolName, BoolCVar, TEXT("inactive default edit"));
			Fixture.ExpectSameCVar(Names::FloatName, FloatCVar, TEXT("inactive default edit"));

			if (IntCVar && BoolCVar && FloatCVar)
			{
				IntCVar->Unset(ECVF_SetByConsole);
				BoolCVar->Unset(ECVF_SetByConsole);
				FloatCVar->Unset(ECVF_SetByConsole);
				Fixture.ExpectAllBaselineEntries(false, TEXT("defaults of the active type are unaffected"));
			}
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsReorderTest, "Refresh.ReorderingPreservesOverrides")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			Fixture.ApplyBaselineOverrides();

			IConsoleVariable* Registered[NumBaselineEntries];
			for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
			{
				Registered[Index] = Fixture.FindCVar(BaselineNames[Index]);
			}

			Algo::Reverse(CVars);
			Fixture.SetCVars(CVars);

			Fixture.ExpectAllBaselineEntries(true, TEXT("after reordering the array"));
			for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
			{
				Fixture.ExpectSameCVar(BaselineNames[Index], Registered[Index], TEXT("after reordering the array"));
			}
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsTypeEditTest, "Refresh.TypeEditRegistersCVarOfNewType")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			for (int32 EditedIndex = 0; EditedIndex < NumBaselineEntries; ++EditedIndex)
			{
				TArray<FDataDrivenConsoleVariable> CVars;
				Fixture.RegisterBaseline(CVars);
				Fixture.ApplyBaselineOverrides();

				// Int -> Float, Bool -> Int, Float -> Bool, each with a default for the new type
				FDataDrivenConsoleVariable& EditedCVar = CVars[EditedIndex];
				switch (EditedIndex)
				{
					case IntIndex:
					{
						EditedCVar.Type = FDataDrivenCVarType::CVarFloat;
						EditedCVar.DefaultValueFloat = 3.25f;
						break;
					}
					case BoolIndex:
					{
						EditedCVar.Type = FDataDrivenCVarType::CVarInt;
						EditedCVar.DefaultValueInt = 8;
						break;
					}
					case FloatIndex:
					{
						EditedCVar.Type = FDataDrivenCVarType::CVarBool;
						EditedCVar.DefaultValueBool = true;
						break;
					}
				}
				Fixture.SetCVars(CVars);

				// The old value cannot be converted to a different type, so the new type starts from its own default
				const FString EditedContext = FString::Printf(TEXT("type of entry %d edited"), EditedIndex);
				switch (EditedIndex)
				{
					case IntIndex:
					{
						Fixture.ExpectFloat(Names::IntName, 3.25f, EditedContext);
						break;
					}
					case BoolIndex:
					{
						Fixture.ExpectInt(Names::BoolName, 8, EditedContext);
						break;
					}
					case FloatIndex:
					{
						Fixture.ExpectBool(Names::FloatName, true, EditedContext);
						break;
					}
				}

				for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
				{
					if (Index != EditedIndex)
					{
						const FString Context = FString::Printf(TEXT("type of entry %d edited, checking entry %d"), EditedIndex, Index);
						Fixture.ExpectBaselineEntry(Index, true, Context);
					}
				}
			}
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsNameEditTest, "Refresh.NameEditRegistersNewCVarAndDropsOldOne")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			for (int32 EditedIndex = 0; EditedIndex < NumBaselineEntries; ++EditedIndex)
			{
				TArray<FDataDrivenConsoleVariable> CVars;
				Fixture.RegisterBaseline(CVars);
				Fixture.ApplyBaselineOverrides();

				CVars[EditedIndex].Name = Names::RenamedName;
				Fixture.SetCVars(CVars);

				const FString EditedContext = FString::Printf(TEXT("entry %d renamed"), EditedIndex);
				Fixture.ExpectUnregistered(BaselineNames[EditedIndex], EditedContext);

				// A rename is a brand new cvar, so the override of the old name must not follow it
				Fixture.ExpectBaselineEntry(EditedIndex, false, EditedContext, Names::RenamedName);

				for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
				{
					if (Index != EditedIndex)
					{
						const FString Context = FString::Printf(TEXT("entry %d renamed, checking entry %d"), EditedIndex, Index);
						Fixture.ExpectBaselineEntry(Index, true, Context);
					}
				}
			}
		});

		return true;
	}

	// ---------------------------------------------------------------------------------------------------------
	// Refreshing after entries are added or removed (e.g. a plugin with config being mounted or unmounted)
	// ---------------------------------------------------------------------------------------------------------

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsAddEntryTest, "Refresh.AddedEntryIsRegisteredAndExistingOnesAreKept")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			Fixture.ApplyBaselineOverrides();

			IConsoleVariable* Registered[NumBaselineEntries];
			for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
			{
				Registered[Index] = Fixture.FindCVar(BaselineNames[Index]);
			}

			CVars.Add(MakeIntCVar(Names::ExtraName, 11));
			Fixture.SetCVars(CVars);

			Fixture.ExpectInt(Names::ExtraName, 11, TEXT("added entry registered with its default"));
			Fixture.ExpectAllBaselineEntries(true, TEXT("existing entries keep their overrides when an entry is added"));
			for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
			{
				Fixture.ExpectSameCVar(BaselineNames[Index], Registered[Index], TEXT("entry added"));
			}

			// Overriding the new entry and refreshing again must keep that override too
			if (IConsoleVariable* ExtraCVar = Fixture.FindRequiredCVar(Names::ExtraName))
			{
				ExtraCVar->Set(12, ECVF_SetByConsole);
				Fixture.SetCVars(CVars);
				Fixture.ExpectInt(Names::ExtraName, 12, TEXT("override of the added entry survives the next refresh"));
			}
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsRemoveEntryTest, "Refresh.RemovedEntryIsUnregisteredAndOthersAreKept")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			for (int32 RemovedIndex = 0; RemovedIndex < NumBaselineEntries; ++RemovedIndex)
			{
				TArray<FDataDrivenConsoleVariable> CVars;
				Fixture.RegisterBaseline(CVars);
				Fixture.ApplyBaselineOverrides();

				IConsoleVariable* Registered[NumBaselineEntries];
				for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
				{
					Registered[Index] = Fixture.FindCVar(BaselineNames[Index]);
				}

				CVars.RemoveAt(RemovedIndex);
				Fixture.SetCVars(CVars);

				Fixture.ExpectUnregistered(BaselineNames[RemovedIndex], FString::Printf(TEXT("entry %d removed"), RemovedIndex));
				for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
				{
					if (Index != RemovedIndex)
					{
						const FString Context = FString::Printf(TEXT("entry %d removed, checking entry %d"), RemovedIndex, Index);
						Fixture.ExpectBaselineEntry(Index, true, Context);
						Fixture.ExpectSameCVar(BaselineNames[Index], Registered[Index], Context);
					}
				}
			}
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsReAddEntryTest, "Refresh.ReAddedEntryLosesItsOverride")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			Fixture.ApplyBaselineOverrides();

			const FDataDrivenConsoleVariable RemovedCVar = CVars[IntIndex];
			CVars.RemoveAt(IntIndex);
			Fixture.SetCVars(CVars);
			Fixture.ExpectUnregistered(Names::IntName, TEXT("entry removed"));

			CVars.Insert(RemovedCVar, IntIndex);
			Fixture.SetCVars(CVars);

			for (int32 Index = 0; Index < NumBaselineEntries; ++Index)
			{
				Fixture.ExpectBaselineEntry(Index, Index != IntIndex, TEXT("entry added back"));
			}
		});

		return true;
	}

	DATA_DRIVEN_CVARS_TEST(FDataDrivenCVarsClearArrayTest, "Refresh.ClearingArrayUnregistersEverything")
	{
		ForEachRefreshMethod([this](ERefreshMethod Method)
		{
			FFixture Fixture(*this, Method);

			TArray<FDataDrivenConsoleVariable> CVars;
			Fixture.RegisterBaseline(CVars);
			Fixture.ApplyBaselineOverrides();

			Fixture.SetCVars({});

			for (const TCHAR* Name : BaselineNames)
			{
				Fixture.ExpectUnregistered(Name, TEXT("array cleared"));
			}
		});

		return true;
	}

#undef DATA_DRIVEN_CVARS_TEST

} // namespace DataDrivenCVarsTests

#endif // WITH_DEV_AUTOMATION_TESTS
