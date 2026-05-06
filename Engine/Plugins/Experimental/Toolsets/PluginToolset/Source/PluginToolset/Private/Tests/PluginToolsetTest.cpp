// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Features/EditorFeatures.h"
#include "Features/IPluginsEditorFeature.h"
#include "Features/IModularFeatures.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "SourceControlHelpers.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "PluginUtils.h"

#include "PluginToolset.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
const EAutomationTestFlags TestFlags =
	EAutomationTestFlags::EditorContext |
	EAutomationTestFlags::ProductFilter |
	EAutomationTestFlags::CriticalPriority;
}

BEGIN_DEFINE_SPEC(
	FPluginToolsetSpec,
	TEXT("AI.Toolsets.PluginToolset"),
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
	TestTrue(*FString::Printf(TEXT("Error contains '%s'"), *ErrorMessage),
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
private:
	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> ExceptionHandler;
END_DEFINE_SPEC(FPluginToolsetSpec)

void FPluginToolsetSpec::Define()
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


	Describe(TEXT("ListEnabledPlugins"), [this]()
	{
		It(TEXT("returns a sorted list"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UPluginToolset::ListEnabledPlugins();
				for (int32 i = 1; i < Names.Num(); ++i)
				{
					TestTrue(TEXT("Sorted"), Names[i - 1] <= Names[i]);
				}
			});
			ExpectNoException();
		});

		It(TEXT("Contains ToolsetRegistry"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UPluginToolset::ListEnabledPlugins();
				TestTrue(TEXT("Contains ToolsetRegistry"), Names.Contains(TEXT("ToolsetRegistry")));
			});
			ExpectNoException();
		});

		It(TEXT("all listed plugins are enabled according to the plugin manager"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UPluginToolset::ListEnabledPlugins();
				for (const FString& Name : Names)
				{
					TestTrue(TEXT("Found plugin with name"), IPluginManager::Get().FindEnabledPlugin(Name).IsValid());
				}
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("ListDiscoveredPlugins"), [this]()
	{
		It(TEXT("returns a sorted list"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UPluginToolset::ListDiscoveredPlugins();
				for (int32 i = 1; i < Names.Num(); ++i)
				{
					TestTrue(TEXT("Sorted"), Names[i - 1] <= Names[i]);
				}
			});
			ExpectNoException();
		});

		It(TEXT("Contains ToolsetRegistry"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UPluginToolset::ListDiscoveredPlugins();
				TestTrue(TEXT("Contains ToolsetRegistry"), Names.Contains(TEXT("ToolsetRegistry")));
			});
			ExpectNoException();
		});

		It(TEXT("all listed plugins are discovered according to the plugin manager"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FString> Names = UPluginToolset::ListDiscoveredPlugins();
				for (const FString& Name : Names)
				{
					TestTrue(TEXT("Found plugin with name"), IPluginManager::Get().FindPlugin(Name).IsValid());
				}
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("GetPluginInfo"), [this]()
	{
		It(TEXT("Returns metadata for enabled plugin"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const FPluginToolsetInfo Info = UPluginToolset::GetPluginInfo(TEXT("ToolsetRegistry"));
				TestFalse(TEXT("Has base dir"), Info.BaseDir.IsEmpty());
			});
			ExpectNoException();
		});

		It(TEXT("Works for code-only plugins"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const FPluginToolsetInfo Info = UPluginToolset::GetPluginInfo(TEXT("PythonScriptPlugin"));
				TestFalse(TEXT("Has base dir"), Info.BaseDir.IsEmpty());
			});
			ExpectNoException();
		});

		It(TEXT("Raises error for nonexistent plugin"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const FPluginToolsetInfo Info = UPluginToolset::GetPluginInfo(TEXT("NonexistentXYZ12345"));
			});
			ExpectExceptionContains(TEXT("PluginToolset"));
		});
	});

	Describe(TEXT("IsEnabled"), [this]()
	{
		It(TEXT("Returns true for ToolsetRegistry"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Enabled"), UPluginToolset::IsEnabled(TEXT("ToolsetRegistry")));
			});
			ExpectNoException();
		});

		It(TEXT("matches plugin's enabled status"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetDiscoveredPlugins())
				{
					TestEqual(TEXT("Enabled"), Plugin->IsEnabled(), UPluginToolset::IsEnabled(Plugin->GetName()));
				}
			});
			ExpectNoException();
		});

		It(TEXT("raise an exception for non-existent plugins"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UPluginToolset::IsEnabled(TEXT("NonexistentPluginXYZ12345"));
			});
			ExpectExceptionContains(TEXT("PluginToolset"));
		});
	});

	Describe(TEXT("GetPluginForAsset"), [this]()
	{
		It(TEXT("Returns plugin name for known asset"),
			[this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				FString Result = UPluginToolset::GetPluginForAsset(TEXT("/ToolsetRegistry/"));
				TestEqual(TEXT("Plugin name"), Result, FString(TEXT("ToolsetRegistry")));
			});
			ExpectNoException();
		});

		It(TEXT("Raises error for unknown asset"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				FString Result = UPluginToolset::GetPluginForAsset(TEXT("/Game/NonexistentAsset12345"));
			});
			ExpectExceptionContains(TEXT("PluginToolset"));
		});
	});



	Describe(TEXT("PluginTemplateDescriptions"), [this]()
	{
		It(TEXT("Returns a list of plugin template descriptions"),
			[this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TArray<FPluginTemplateDescriptionToolsetInfo> Result = UPluginToolset::GetPluginTemplateDescriptions();
				TestTrue(TEXT("Non-empty result"), !Result.IsEmpty());
			});
			ExpectNoException();
		});

		It(TEXT("all results can be found by FindPluginTemplateDescriptionForToolsetInfo"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FPluginTemplateDescriptionToolsetInfo> Infos = UPluginToolset::GetPluginTemplateDescriptions();
				for (const FPluginTemplateDescriptionToolsetInfo& Info : Infos)
				{
					TestTrue(TEXT("Found template"), UPluginToolset::FindPluginTemplateDescriptionForToolsetInfo(Info).IsValid());
				}
			});
			ExpectNoException();
		});

		It(TEXT("empty info produces null result from FindPluginTemplateDescriptionForToolsetInfo"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestFalse(TEXT("Null result"),
					UPluginToolset::FindPluginTemplateDescriptionForToolsetInfo(FPluginTemplateDescriptionToolsetInfo{}).IsValid());
			});
			ExpectNoException();
		});
	});

	Describe(TEXT("IsPluginCreationAllowed"), [this]()
	{
		It(TEXT("matches GEditorIni bCanCreatePluginsFromBrowser"), [this]()
		{
			bool bExpected = true;
			GConfig->GetBool(TEXT("EditorSettings"), TEXT("bCanCreatePluginsFromBrowser"), bExpected, GEditorIni);

			bool bResult = false;
			ExceptionHandler->CaptureErrorsIn([this, &bResult]()
			{
				bResult = UPluginToolset::IsPluginCreationAllowed();
			});

			TestEqual(TEXT("Result matches config"), bResult, bExpected);
			if (bExpected)
			{
				ExpectNoException();
			}
			else
			{
				ExpectExceptionContains(TEXT("PluginToolset"));
			}
		});
	});

	Describe(TEXT("ValidateNewPluginNameAndLocation"), [this]()
	{
		It(TEXT("Returns true for valid name and location"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Valid"), UPluginToolset::ValidateNewPluginNameAndLocation(
					TEXT("TestPluginXYZ12345Valid"), FPaths::ProjectPluginsDir()));
			});
			ExpectNoException();
		});

		It(TEXT("Raises error for taken plugin name"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UPluginToolset::ValidateNewPluginNameAndLocation(
					TEXT("ToolsetRegistry"), FPaths::ProjectPluginsDir());
			});
			ExpectExceptionContains(TEXT("PluginToolset"));
		});

		It(TEXT("Raises error for empty name"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UPluginToolset::ValidateNewPluginNameAndLocation(TEXT(""), FPaths::ProjectPluginsDir());
			});
			ExpectExceptionContains(TEXT("PluginToolset"));
		});
	});

	Describe(TEXT("CreatePlugin"), [this]()
	{
		It(TEXT("Raises error for taken plugin name"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				const TArray<FPluginTemplateDescriptionToolsetInfo> Infos = UPluginToolset::GetPluginTemplateDescriptions();
				if (!Infos.IsEmpty())
				{
					UPluginToolset::CreatePlugin(
						TEXT("ToolsetRegistry"), FPaths::ProjectPluginsDir(), Infos[0], TEXT(""));
				}
			});
			ExpectExceptionContains(TEXT("PluginToolset"));
		});

		It(TEXT("Raises error for unresolvable template"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UPluginToolset::CreatePlugin(
					TEXT("TestPluginXYZ12345Valid"), FPaths::ProjectPluginsDir(),
					FPluginTemplateDescriptionToolsetInfo{}, TEXT(""));
			});
			ExpectExceptionContains(TEXT("PluginToolset"));
		});

		It(TEXT("Successfully creates a plugin"), [this]()
		{
			bool bCreationAllowed = true;
			GConfig->GetBool(TEXT("EditorSettings"), TEXT("bCanCreatePluginsFromBrowser"), bCreationAllowed, GEditorIni);
			if (!bCreationAllowed)
			{
				AddInfo(TEXT("Plugin creation is not allowed in this project. Skipping test."));
				ExceptionHandler.Reset();
				return;
			}

			if (IModularFeatures::Get().IsModularFeatureAvailable(EditorFeatures::PluginsEditor))
			{
				// Test plugin template (mostly exists so it can be marked as explicitly loaded)
				struct FPluginToolsetTestPluginTemplate : public FPluginTemplateDescription
				{
					FPluginToolsetTestPluginTemplate()
						: FPluginTemplateDescription(FText::FromString(TEXT("PluginToolsetTestPluginTemplate")),
							FText::FromString(TEXT("Plugin template for testing creating plugins")),
							IPluginManager::Get().FindPlugin(TEXT("PluginToolset"))->GetBaseDir() / TEXT("TestPluginTemplate"),
							false, EHostType::Editor)
					{
					}

					virtual void CustomizeDescriptorBeforeCreation(FPluginDescriptor& Descriptor) override
					{
						Descriptor.bExplicitlyLoaded = true;
					}
				};

				// Add test template to plugin editor
				TSharedRef<FPluginTemplateDescription> TestTemplate = MakeShareable(new FPluginToolsetTestPluginTemplate());

				IPluginsEditorFeature& PluginEditor =
					IModularFeatures::Get().GetModularFeature<IPluginsEditorFeature>(EditorFeatures::PluginsEditor);
				PluginEditor.RegisterPluginTemplate(TestTemplate);


				// Create our info for our actual test.
				FPluginTemplateDescriptionToolsetInfo Info;
				Info.Name = TestTemplate->Name;
				Info.Description = TestTemplate->Description;
				Info.OnDiskPath = TestTemplate->OnDiskPath;

				const FString PluginName = TEXT("PluginToolsetTestXYZ12345");
				const FString PluginLocation = FPaths::ProjectPluginsDir();

				ExceptionHandler->CaptureErrorsIn([this, Info, &PluginName, &PluginLocation]()
				{
					TestTrue(TEXT("Created successfully"),
						UPluginToolset::CreatePlugin(PluginName, PluginLocation, Info, TEXT("Test plugin")));
				});


				// Now clean up
				const FString PluginFilePath = FPluginUtils::GetPluginFilePath(PluginLocation, PluginName, /*bFullPath*/ true);

				// Remove from project config before unloading so that RefreshPluginsList (called
				// internally by UnloadPlugin) doesn't re-enable the plugin when it re-discovers it.
				FText DisableReason;
				IProjectManager::Get().SetPluginEnabled(PluginName, false, DisableReason);

				FText UnloadFailReason;
				FPluginUtils::UnloadPlugin(PluginName, &UnloadFailReason);

				// RemoveFromPluginsList expects the .uplugin file path, not the plugin name.
				FText RemoveFailReason;
				TestTrue(TEXT("PluginRemoveSuccess"), IPluginManager::Get().RemoveFromPluginsList(PluginFilePath, &RemoveFailReason));

				if (USourceControlHelpers::IsAvailable())
				{
					// Revert the pending p4 add operations for all files in the plugin directory.
					TArray<FString> FilesToRevert;
					IFileManager::Get().FindFilesRecursive(FilesToRevert, *(PluginLocation / PluginName), TEXT("*"), true, false);
					if (FilesToRevert.Num() > 0)
					{
						USourceControlHelpers::RevertFiles(FilesToRevert);
					}
				}
				IFileManager::Get().DeleteDirectory(*(PluginLocation / PluginName), false, true);

				PluginEditor.UnregisterPluginTemplate(TestTemplate);
				ExpectNoException();
			}
		});
	});

	Describe(TEXT("IsPluginModificationAllowed"), [this]()
	{
		It(TEXT("matches GEditorIni bCanModifyPluginsFromBrowser"), [this]()
		{
			bool bExpected = true;
			GConfig->GetBool(TEXT("EditorSettings"), TEXT("bCanModifyPluginsFromBrowser"), bExpected, GEditorIni);

			bool bResult = false;
			ExceptionHandler->CaptureErrorsIn([this, &bResult]()
			{
				bResult = UPluginToolset::IsPluginModificationAllowed();
			});

			TestEqual(TEXT("Result matches config"), bResult, bExpected);
			if (bExpected)
			{
				ExpectNoException();
			}
			else
			{
				ExpectExceptionContains(TEXT("PluginToolset"));
			}
		});
	});

	Describe(TEXT("SetPluginEnabled"), [this]()
	{
		It(TEXT("Raises error for nonexistent plugin"), [this]()
		{
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				UPluginToolset::SetPluginEnabled(TEXT("NonexistentXYZ12345"), true);
			});
			ExpectExceptionContains(TEXT("PluginToolset"));
		});

		It(TEXT("Disables and re-enables an existing plugin"), [this]()
		{
			bool bModificationAllowed = true;
			GConfig->GetBool(TEXT("EditorSettings"), TEXT("bCanModifyPluginsFromBrowser"), bModificationAllowed, GEditorIni);
			if (!bModificationAllowed)
			{
				ExceptionHandler.Reset();
				return;
			}

			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Disabled"), UPluginToolset::SetPluginEnabled(TEXT("ToolsetRegistry"), false));
			});
			ExpectNoException();

			ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
			ExceptionHandler->CaptureErrorsIn([this]()
			{
				TestTrue(TEXT("Re-enabled"), UPluginToolset::SetPluginEnabled(TEXT("ToolsetRegistry"), true));
			});
			ExpectNoException();
		});
	});
}
#endif
