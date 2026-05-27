// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetRegistry/AssetRegistryModule.h"
#include "GameFeatureAction.h"
#include "GameFeatureData.h"
#include "GameFeaturesToolset.h"
#include "GameFeaturesSubsystem.h"
#include "GameFeaturesSubsystemSettings.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/AutomationTest.h"
#include "SourceControlHelpers.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	const EAutomationTestFlags TestFlags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;
}

BEGIN_DEFINE_SPEC(FGameFeaturesToolsetSpec, "AIAssistant.Toolsets.GameFeatureToolset.GameFeaturesToolsetSpec",
	TestFlags)
// Ensure no blueprint script exceptions were caught and clear the handler.
void ExpectNoException()
{
	check(ExceptionHandler.IsValid());
	TestEqual(TEXT("Error"), *ExceptionHandler->GetException(), TEXT(""));
	ExceptionHandler.Reset();
}

// Ensure blueprint script exception was caught and contains the error message, then clear the
// handler.
void ExpectExceptionContains(const FString& ErrorMessage)
{
	check(ExceptionHandler.IsValid());
	TestTrue(
		*FString::Printf(TEXT("Error contains '%s'"), *ErrorMessage),
		ExceptionHandler->GetException().Contains(ErrorMessage));
	ExceptionHandler.Reset();
}

// Ensure blueprint script exception was caught and clear the handler.
void ExpectException()
{
	check(ExceptionHandler.IsValid());
	TestNotEqual(TEXT("Has Error"), *ExceptionHandler->GetException(), TEXT(""));
	ExceptionHandler.Reset();
}

// Returns false when the descriptor file is read-only and source control is not
// available to check it out -- typical of unattended CI runs where the workspace is
// synced read-only and no Perforce client is configured. Used to skip the descriptor
// write-path tests cleanly in that environment. Mirrors PluginToolsetTest's helper.
bool CanModifyPluginDescriptor(const TSharedRef<IPlugin>& Plugin)
{
	if (!IFileManager::Get().IsReadOnly(*Plugin->GetDescriptorFileName()))
	{
		return true;
	}
	return USourceControlHelpers::IsAvailable();
}
private:
	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> ExceptionHandler;

END_DEFINE_SPEC(FGameFeaturesToolsetSpec)

void FGameFeaturesToolsetSpec::Define()
{
	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	});

	AfterEach([this]()
	{
		if (ExceptionHandler.IsValid())
		{
			ExpectNoException();
		}
	});

	Describe(TEXT("ListEnabledGameFeaturePlugins"), [this]()
	{
		It(TEXT("returns a sorted list"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UGameFeaturesToolset::ListEnabledGameFeaturePlugins();
				for (int32 i = 1; i < Names.Num(); ++i)
				{
					TestTrue(TEXT("Sorted"), Names[i - 1] <= Names[i]);
				}
			});
			ExpectNoException();
		});

		It(TEXT("does not include non-game features plugins"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UGameFeaturesToolset::ListEnabledGameFeaturePlugins();
				// ToolsetRegistry is not a game feature plugin
				TestFalse(TEXT("ToolsetRegistry excluded"), Names.Contains(TEXT("ToolsetRegistry")));
			});
			ExpectNoException();
		});

		It(TEXT("only includes plugins that are enabled by the plugin manager"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UGameFeaturesToolset::ListEnabledGameFeaturePlugins();
				TSet<FString> DiscoveredNames;
				for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPlugins())
				{
					DiscoveredNames.Add(Plugin->GetName());
				}
				for (const FString& Name : Names)
				{
					TestTrue(
						FString::Printf(TEXT("'%s' is a discovered plugin"), *Name),
						DiscoveredNames.Contains(Name));
				}
			});
			ExpectNoException();
		});


		It(TEXT("only includes plugins known to game features subsystem"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesSubsystem* Subsystem = GEngine ?
					GEngine->GetEngineSubsystem<UGameFeaturesSubsystem>() : nullptr;
				if (TestNotNull(TEXT("game features subsystem"), Subsystem))
				{
					check(Subsystem); // Silence static analysis warning about Subsystem being null.
					const TArray<FString> Names = UGameFeaturesToolset::ListEnabledGameFeaturePlugins();
					for (const FString& Name : Names)
					{
						FString PluginURL;
						TestTrue(
							FString::Printf(TEXT("GameFeaturesSubsystem GetPluginURLByName succeeded for '%s'"), *Name), 
							Subsystem->GetPluginURLByName(Name, PluginURL));
					}
				}
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("ListDiscoveredGameFeaturePlugins"), [this]()
	{
		It(TEXT("returns a sorted list"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UGameFeaturesToolset::ListDiscoveredGameFeaturePlugins();
				for (int32 i = 1; i < Names.Num(); ++i)
				{
					TestTrue(TEXT("Sorted"), Names[i - 1] <= Names[i]);
				}
			});
			ExpectNoException();
		});

		It(TEXT("does not include non-game features plugins"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UGameFeaturesToolset::ListDiscoveredGameFeaturePlugins();
				// ToolsetRegistry is not a game feature plugin
				TestFalse(TEXT("ToolsetRegistry excluded"), Names.Contains(TEXT("ToolsetRegistry")));
			});
			ExpectNoException();
		});

		It(TEXT("only includes plugins that are discovered by the plugin manager"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UGameFeaturesToolset::ListDiscoveredGameFeaturePlugins();
				TSet<FString> DiscoveredNames;
				for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
				{
					DiscoveredNames.Add(Plugin->GetName());
				}
				for (const FString& Name : Names)
				{
					TestTrue(
						FString::Printf(TEXT("'%s' is a discovered plugin"), *Name),
						DiscoveredNames.Contains(Name));
				}
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("IsGameFeaturePlugin"), [this]()
	{
		It(TEXT("Nonexistent plugin produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestFalse(TEXT("returned state"),
					UGameFeaturesToolset::IsGameFeaturePlugin(TEXT("UnknownTestPluginXYZ123")));
			});
			ExpectExceptionContains(TEXT("GameFeaturesToolset"));
		});

		It(TEXT("Non game feature plugin returns false"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestFalse(TEXT("returned state"),
					UGameFeaturesToolset::IsGameFeaturePlugin(TEXT("ToolsetRegistry")));
			});
			ExpectNoException();
		});

		It(TEXT("active game feature plugin produces true"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesSubsystem* Subsystem = GEngine ?
					GEngine->GetEngineSubsystem<UGameFeaturesSubsystem>() : nullptr;

				if (TestNotNull(TEXT("game features subsystem"), Subsystem))
				{
					check(Subsystem); // Silence static analysis warning about Subsystem being null.
					Subsystem->ForEachActiveGameFeature<UGameFeatureData>(
						[this](const UGameFeatureData* Data)
					{
						if (TestNotNull(TEXT("game feature data"), Data))
						{
							FString PluginName;
							Data->GetPluginName(PluginName);
							TestTrue(TEXT("returned state"),
								UGameFeaturesToolset::IsGameFeaturePlugin(PluginName));
						}
					}
					);
				}
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("GetGameFeatureState"), [this]()
	{
		It(TEXT("Nonexistent plugin produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestEqual(TEXT("returned state"), EPluginToolsetGFPState::Unknown,
					UGameFeaturesToolset::GetGameFeatureState(TEXT("UnknownTestPluginXYZ123")));
			});
			ExpectExceptionContains(TEXT("GameFeaturesToolset"));
		});

		It(TEXT("Non game feature plugin produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestEqual(TEXT("returned state"), EPluginToolsetGFPState::Unknown,
					UGameFeaturesToolset::GetGameFeatureState(TEXT("ToolsetRegistry")));
			});
			ExpectExceptionContains(TEXT("GameFeaturesToolset"));
		});

		It(TEXT("active game feature plugin produces active result"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesSubsystem* Subsystem = GEngine ?
					GEngine->GetEngineSubsystem<UGameFeaturesSubsystem>() : nullptr;

				if (TestNotNull(TEXT("game features subsystem"), Subsystem))
				{
					check(Subsystem); // Silence static analysis warning about Subsystem being null.
					Subsystem->ForEachActiveGameFeature<UGameFeatureData>(
						[this](const UGameFeatureData* Data)
					{
						if (TestNotNull(TEXT("game feature data"), Data))
						{
							FString PluginName;
							Data->GetPluginName(PluginName);
							TestEqual(TEXT("returned state"), EPluginToolsetGFPState::Active,
								UGameFeaturesToolset::GetGameFeatureState(PluginName));
							TestTrue(TEXT("returned active result"),
								UGameFeaturesToolset::IsGameFeatureActive(PluginName));
						}
					}
					);
				}
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("GetGameFeaturePluginDetails"), [this]()
	{
		It(TEXT("Nonexistent plugin produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesToolset::GetGameFeaturePluginDetails(TEXT("UnknownTestPluginXYZ123"));
			});
			ExpectExceptionContains(TEXT("GameFeaturesToolset"));
		});

		It(TEXT("Non game feature plugin produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesToolset::GetGameFeaturePluginDetails(TEXT("ToolsetRegistry"));
			});
			ExpectExceptionContains(TEXT("GameFeaturesToolset"));
		});

		It(TEXT("active game feature plugin returns sensible details"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesSubsystem* Subsystem = GEngine ?
					GEngine->GetEngineSubsystem<UGameFeaturesSubsystem>() : nullptr;

				if (TestNotNull(TEXT("game features subsystem"), Subsystem))
				{
					check(Subsystem);
					Subsystem->ForEachActiveGameFeature<UGameFeatureData>(
						[this](const UGameFeatureData* Data)
					{
						if (TestNotNull(TEXT("game feature data"), Data))
						{
							FString PluginName;
							Data->GetPluginName(PluginName);
							const FGameFeaturePluginDetailsToolsetInfo Info =
								UGameFeaturesToolset::GetGameFeaturePluginDetails(PluginName);
							// An active GFP must have resolved to a non-Invalid state.
							TestNotEqual(TEXT("BuiltInAutoState resolved"),
								Info.BuiltInAutoState, EPluginToolsetGFPAutoState::Invalid);
							// AdditionalMetadata contains exactly the configured keys.
							const TArray<FString>& ConfiguredKeys =
								GetDefault<UGameFeaturesSubsystemSettings>()->AdditionalPluginMetadataKeys;
							TestEqual(TEXT("AdditionalMetadata size matches configured keys"),
								Info.AdditionalMetadata.Num(), ConfiguredKeys.Num());
							for (const FString& Key : ConfiguredKeys)
							{
								TestTrue(
									FString::Printf(TEXT("AdditionalMetadata contains '%s'"), *Key),
									Info.AdditionalMetadata.Contains(Key));
							}
						}
					}
					);
				}
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("GetConfiguredAdditionalMetadataKeys"), [this]()
	{
		It(TEXT("matches the GameFeatures subsystem settings"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TArray<FString> Expected =
					GetDefault<UGameFeaturesSubsystemSettings>()->AdditionalPluginMetadataKeys;
				Expected.Sort();
				const TArray<FString> Actual =
					UGameFeaturesToolset::GetConfiguredAdditionalMetadataKeys();
				TestEqual(TEXT("Count"), Actual.Num(), Expected.Num());
				for (int32 i = 0; i < Actual.Num() && i < Expected.Num(); ++i)
				{
					TestEqual(TEXT("Sorted key matches"), Actual[i], Expected[i]);
				}
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("SetGameFeaturePluginBuiltInAutoState"), [this]()
	{
		It(TEXT("Invalid state produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesToolset::SetGameFeaturePluginBuiltInAutoState(
					TEXT("UnknownTestPluginXYZ123"),
					EPluginToolsetGFPAutoState::Invalid);
			});
			ExpectExceptionContains(TEXT("Invalid"));
		});

		It(TEXT("Nonexistent plugin produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesToolset::SetGameFeaturePluginBuiltInAutoState(
					TEXT("UnknownTestPluginXYZ123"),
					EPluginToolsetGFPAutoState::Loaded);
			});
			ExpectExceptionContains(TEXT("GameFeaturesToolset"));
		});

		It(TEXT("Non game feature plugin produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesToolset::SetGameFeaturePluginBuiltInAutoState(
					TEXT("ToolsetRegistry"),
					EPluginToolsetGFPAutoState::Loaded);
			});
			ExpectExceptionContains(TEXT("GameFeaturesToolset"));
		});

		It(TEXT("round-trips a state change against an active GFP when the descriptor is modifiable"), [this]()
		{
			TSharedPtr<IPlugin> TargetPlugin;
			ExceptionHandler->CaptureErrorsIn([this, &TargetPlugin]()
			{
				UGameFeaturesSubsystem* Subsystem = GEngine ?
					GEngine->GetEngineSubsystem<UGameFeaturesSubsystem>() : nullptr;
				if (!TestNotNull(TEXT("game features subsystem"), Subsystem))
				{
					return;
				}
				check(Subsystem);

				FString TargetName;
				Subsystem->ForEachActiveGameFeature<UGameFeatureData>(
					[&TargetName](const UGameFeatureData* Data)
				{
					if (Data && TargetName.IsEmpty())
					{
						Data->GetPluginName(TargetName);
					}
				});
				if (TargetName.IsEmpty())
				{
					return;
				}

				TargetPlugin = IPluginManager::Get().FindPlugin(TargetName);
				if (!TargetPlugin.IsValid() || !CanModifyPluginDescriptor(TargetPlugin.ToSharedRef()))
				{
					TargetPlugin.Reset();
					return;
				}

				// Match PluginToolsetTest: explicitly check out via SCC so the write-path is
				// exercised even though SetGameFeaturePluginBuiltInAutoState does not auto-checkout.
				const FString DescriptorFile = TargetPlugin->GetDescriptorFileName();
				if (USourceControlHelpers::IsAvailable())
				{
					USourceControlHelpers::CheckOutOrAddFile(DescriptorFile);
				}

				const FGameFeaturePluginDetailsToolsetInfo Before =
					UGameFeaturesToolset::GetGameFeaturePluginDetails(TargetName);
				const EPluginToolsetGFPAutoState OriginalState = Before.BuiltInAutoState;

				// Choose a different valid state for the round-trip.
				const EPluginToolsetGFPAutoState SwappedState =
					(OriginalState == EPluginToolsetGFPAutoState::Loaded)
					? EPluginToolsetGFPAutoState::Active
					: EPluginToolsetGFPAutoState::Loaded;

				const FGameFeaturePluginDetailsToolsetInfo AfterSwap =
					UGameFeaturesToolset::SetGameFeaturePluginBuiltInAutoState(TargetName, SwappedState);
				TestEqual(TEXT("BuiltInAutoState updated"),
					AfterSwap.BuiltInAutoState, SwappedState);

				if (OriginalState != EPluginToolsetGFPAutoState::Invalid)
				{
					const FGameFeaturePluginDetailsToolsetInfo Restored =
						UGameFeaturesToolset::SetGameFeaturePluginBuiltInAutoState(TargetName, OriginalState);
					TestEqual(TEXT("BuiltInAutoState restored"),
						Restored.BuiltInAutoState, OriginalState);
				}
			});
			ExpectNoException();

			// Revert SCC changes so the test is non-destructive.
			if (TargetPlugin.IsValid() && USourceControlHelpers::IsAvailable())
			{
				USourceControlHelpers::RevertFiles({ TargetPlugin->GetDescriptorFileName() });
			}
		});
	});

	Describe(TEXT("SetGameFeaturePluginMetadataValue"), [this]()
	{
		It(TEXT("Unconfigured key produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesToolset::SetGameFeaturePluginMetadataValue(
					TEXT("UnknownTestPluginXYZ123"),
					TEXT("ZZ_UnconfiguredKeyForToolsetTest"),
					TEXT("true"));
			});
			ExpectExceptionContains(TEXT("AdditionalPluginMetadataKeys"));
		});

		It(TEXT("Malformed JSON produces an error"), [this]()
		{
			const TArray<FString>& Keys =
				GetDefault<UGameFeaturesSubsystemSettings>()->AdditionalPluginMetadataKeys;
			if (Keys.Num() == 0)
			{
				return;  // Need at least one configured key to exercise the JSON parse path.
			}
			const FString SomeKey = Keys[0];
			ExceptionHandler->CaptureErrorsIn([this, &SomeKey]()
			{
				UGameFeaturesToolset::SetGameFeaturePluginMetadataValue(
					TEXT("UnknownTestPluginXYZ123"),
					SomeKey,
					TEXT("{ not json"));
			});
			ExpectExceptionContains(TEXT("not valid JSON"));
		});

		It(TEXT("round-trips a value through a modifiable GFP descriptor"), [this]()
		{
			TSharedPtr<IPlugin> TargetPlugin;
			ExceptionHandler->CaptureErrorsIn([this, &TargetPlugin]()
			{
				const TArray<FString>& Keys =
					GetDefault<UGameFeaturesSubsystemSettings>()->AdditionalPluginMetadataKeys;
				if (Keys.Num() == 0)
				{
					return;  // Nothing configured to write.
				}

				UGameFeaturesSubsystem* Subsystem = GEngine ?
					GEngine->GetEngineSubsystem<UGameFeaturesSubsystem>() : nullptr;
				if (!TestNotNull(TEXT("game features subsystem"), Subsystem))
				{
					return;
				}
				check(Subsystem);

				FString TargetName;
				Subsystem->ForEachActiveGameFeature<UGameFeatureData>(
					[&TargetName](const UGameFeatureData* Data)
				{
					if (Data && TargetName.IsEmpty())
					{
						Data->GetPluginName(TargetName);
					}
				});
				if (TargetName.IsEmpty())
				{
					return;
				}

				TargetPlugin = IPluginManager::Get().FindPlugin(TargetName);
				if (!TargetPlugin.IsValid() || !CanModifyPluginDescriptor(TargetPlugin.ToSharedRef()))
				{
					TargetPlugin.Reset();
					return;
				}

				const FString DescriptorFile = TargetPlugin->GetDescriptorFileName();
				if (USourceControlHelpers::IsAvailable())
				{
					USourceControlHelpers::CheckOutOrAddFile(DescriptorFile);
				}

				const FString TestKey = Keys[0];
				const FGameFeaturePluginDetailsToolsetInfo Before =
					UGameFeaturesToolset::GetGameFeaturePluginDetails(TargetName);
				const FString OriginalValue = Before.AdditionalMetadata.FindRef(TestKey);

				const FGameFeaturePluginDetailsToolsetInfo AfterWrite =
					UGameFeaturesToolset::SetGameFeaturePluginMetadataValue(
						TargetName, TestKey, TEXT("\"toolset-test-value\""));
				TestEqual(TEXT("string round-trip"),
					AfterWrite.AdditionalMetadata.FindRef(TestKey),
					FString(TEXT("\"toolset-test-value\"")));

				if (OriginalValue.IsEmpty() || OriginalValue == TEXT("\"\""))
				{
					UGameFeaturesToolset::RemoveGameFeaturePluginMetadataValue(TargetName, TestKey);
				}
				else
				{
					UGameFeaturesToolset::SetGameFeaturePluginMetadataValue(
						TargetName, TestKey, OriginalValue);
				}
			});
			ExpectNoException();

			if (TargetPlugin.IsValid() && USourceControlHelpers::IsAvailable())
			{
				USourceControlHelpers::RevertFiles({ TargetPlugin->GetDescriptorFileName() });
			}
		});
	});

	Describe(TEXT("RemoveGameFeaturePluginMetadataValue"), [this]()
	{
		It(TEXT("Unconfigured key produces an error"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UGameFeaturesToolset::RemoveGameFeaturePluginMetadataValue(
					TEXT("UnknownTestPluginXYZ123"),
					TEXT("ZZ_UnconfiguredKeyForToolsetTest"));
			});
			ExpectExceptionContains(TEXT("AdditionalPluginMetadataKeys"));
		});

		It(TEXT("round-trips a remove through a modifiable GFP descriptor"), [this]()
		{
			TSharedPtr<IPlugin> TargetPlugin;
			ExceptionHandler->CaptureErrorsIn([this, &TargetPlugin]()
			{
				const TArray<FString>& Keys =
					GetDefault<UGameFeaturesSubsystemSettings>()->AdditionalPluginMetadataKeys;
				if (Keys.Num() == 0)
				{
					AddInfo(TEXT("No AdditionalPluginMetadataKeys found. Skipping test."));
					return;
				}

				UGameFeaturesSubsystem* Subsystem = GEngine ?
					GEngine->GetEngineSubsystem<UGameFeaturesSubsystem>() : nullptr;
				if (!TestNotNull(TEXT("game features subsystem"), Subsystem))
				{
					return;
				}
				check(Subsystem);

				FString TargetName;
				Subsystem->ForEachActiveGameFeature<UGameFeatureData>(
					[&TargetName](const UGameFeatureData* Data)
				{
					if (Data && TargetName.IsEmpty())
					{
						Data->GetPluginName(TargetName);
					}
				});
				if (TargetName.IsEmpty())
				{
					AddInfo(TEXT("No GameFeature plugins found. Skipping test."));
					return;
				}

				TargetPlugin = IPluginManager::Get().FindPlugin(TargetName);
				if (!TargetPlugin.IsValid() || !CanModifyPluginDescriptor(TargetPlugin.ToSharedRef()))
				{
					AddInfo(TEXT("Cannot modify plugin descriptors. Skipping test."));
					TargetPlugin.Reset();
					return;
				}

				const FString DescriptorFile = TargetPlugin->GetDescriptorFileName();
				if (USourceControlHelpers::IsAvailable())
				{
					USourceControlHelpers::CheckOutOrAddFile(DescriptorFile);
				}

				const FString TestKey = Keys[0];
				const FGameFeaturePluginDetailsToolsetInfo Before =
					UGameFeaturesToolset::GetGameFeaturePluginDetails(TargetName);
				const FString OriginalValue = Before.AdditionalMetadata.FindRef(TestKey);

				// Stage a known value so the remove has something concrete to clear.
				UGameFeaturesToolset::SetGameFeaturePluginMetadataValue(
					TargetName, TestKey, TEXT("\"toolset-pre-remove-value\""));

				const FGameFeaturePluginDetailsToolsetInfo AfterRemove =
					UGameFeaturesToolset::RemoveGameFeaturePluginMetadataValue(TargetName, TestKey);
				// Removed keys round-trip as the empty string -- the engine parser's default
				// for missing keys, which BuildInfoFromDescriptor mirrors honestly.
				TestEqual(TEXT("removed key resolves to empty string"),
					AfterRemove.AdditionalMetadata.FindRef(TestKey),
					FString());

				// Restore original value if there was one.
				if (!OriginalValue.IsEmpty())
				{
					UGameFeaturesToolset::SetGameFeaturePluginMetadataValue(
						TargetName, TestKey, OriginalValue);
				}
			});
			ExpectNoException();

			if (TargetPlugin.IsValid() && USourceControlHelpers::IsAvailable())
			{
				USourceControlHelpers::RevertFiles({ TargetPlugin->GetDescriptorFileName() });
			}
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
