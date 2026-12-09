// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Algo/Find.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBox.h"
#include "ToolMenus.h"
#include "Misc/ScopeExit.h"
#include "ShowFlags.h"
#include "Viewport/CharacterEditorViewportMenus.h"
#include "Tools/Viewport/CharacterEditViewportProfileTool.h"
#include "Tools/Viewport/ICharacterViewportProfileController.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace UE::Character::Private
{
	class FScopedViewportProfileTestTransactionBuffer
	{
	public:
		FScopedViewportProfileTestTransactionBuffer()
		{
			if (GEditor == nullptr || GEditor->Trans.Get() == nullptr || GEditor->Trans->IsActive() || GIsTransacting)
			{
				return;
			}

			OriginalBuffer.Reset(GEditor->Trans.Get());
			TestBuffer.Reset(NewObject<UTransBuffer>(GetTransientPackage()));
			if (!TestBuffer.IsValid())
			{
				OriginalBuffer.Reset();
				return;
			}

			TestBuffer->SetFlags(RF_Transient);
			TestBuffer->Initialize(1024 * 1024);
			GEditor->Trans = TestBuffer.Get();
			bInstalled = true;
		}

		~FScopedViewportProfileTestTransactionBuffer()
		{
			if (bInstalled && GEditor != nullptr)
			{
				GEditor->Trans = OriginalBuffer.Get();
			}
		}

		bool IsValid() const
		{
			return bInstalled;
		}

	private:
		TStrongObjectPtr<UTransactor> OriginalBuffer;
		TStrongObjectPtr<UTransBuffer> TestBuffer;
		bool bInstalled = false;
	};

	class FViewportProfileTestController final : public ICharacterViewportProfileController
	{
	public:
		virtual void ApplyViewportProfile(const FCharacterEditViewportProfile& InProfile) override
		{
			LastProfile = InProfile;
			bHasProfileChanges = false;
			++NumApplications;
		}

		virtual void ApplyShowFlagOverrides(const TArray<FEngineShowFlagsSetting>& InSettings) override
		{
			LastProfile.ShowFlagSettings = InSettings;
			++NumShowFlagApplications;
		}

		virtual bool ResetShowFlagOverrides(const TArray<FEngineShowFlagsSetting>& InSettings) override
		{
			bool bFlagsChanged = bHasProfileChanges || LastProfile.ShowFlagSettings.Num() != InSettings.Num();
			for (const FEngineShowFlagsSetting& Setting : LastProfile.ShowFlagSettings)
			{
				const FEngineShowFlagsSetting* NewSetting = Algo::FindBy(InSettings, Setting.ShowFlagName, &FEngineShowFlagsSetting::ShowFlagName);
				if (!NewSetting || NewSetting->Enabled != Setting.Enabled)
				{
					bFlagsChanged = true;
				}
			}
			ApplyShowFlagOverrides(InSettings);
			bHasProfileChanges = false;
			return bFlagsChanged;
		}

		virtual bool TryGetEffectiveShowFlag(const FString& InShowFlagName, bool& bOutEnabled) const override
		{
			const int32 FlagIndex = FEngineShowFlags::FindIndexByName(*InShowFlagName);
			if (FlagIndex == INDEX_NONE)
			{
				return false;
			}
			FEngineShowFlags EffectiveFlags(ESFIM_Editor);
			for (const FEngineShowFlagsSetting& Setting : LastProfile.ShowFlagSettings)
			{
				const int32 SettingIndex = FEngineShowFlags::FindIndexByName(*Setting.ShowFlagName);
				if (SettingIndex != INDEX_NONE)
				{
					EffectiveFlags.SetSingleFlag(static_cast<uint32>(SettingIndex), Setting.Enabled);
				}
			}
			bOutEnabled = EffectiveFlags.GetSingleFlag(static_cast<uint32>(FlagIndex));
			return true;
		}

		virtual void SetShowFlagOverrideChangedCallback(TFunction<void(const FString&, bool)> InCallback) override
		{
			ShowFlagOverrideChangedCallback = MoveTemp(InCallback);
		}

		virtual void ApplyDebugSettings(const FCharacterViewportDebugSettings&) override
		{
		}

		virtual void RestoreDebugSettings() override
		{
		}

		virtual bool IsDebugPartAvailable(FName) const override
		{
			return false;
		}

		virtual bool AreGlobalBonesEnabled() const override
		{
			return false;
		}

		virtual void SetPostProcessSettings(const FPostProcessSettings& InSettings) override
		{
			LastProfile.PostProcessSettings = InSettings;
			++NumPostProcessApplications;
		}

		virtual void SetTextureStreamingBoost(int32 InBoost) override
		{
			StreamingBoost = InBoost;
		}

		virtual void RestoreViewportSettings() override
		{
			++NumRestores;
		}

		virtual bool HasViewportProfileChanges(const FCharacterEditViewportProfile& InProfile, int32 InTextureStreamingBoost) const override
		{
			return bHasProfileChanges || !FPostProcessSettings::StaticStruct()->CompareScriptStruct(
				&LastProfile.PostProcessSettings, &InProfile.PostProcessSettings, PPF_None);
		}

		bool bHasProfileChanges = false;
		FCharacterEditViewportProfile LastProfile;
		int32 StreamingBoost = 0;
		int32 NumApplications = 0;
		int32 NumPostProcessApplications = 0;
		int32 NumShowFlagApplications = 0;
		int32 NumRestores = 0;
		TFunction<void(const FString&, bool)> ShowFlagOverrideChangedCallback;
	};

	static const FUIAction* FindInlineMenuAction(const TSharedRef<SMultiBoxWidget>& InWidget, FName InEntryName, EMultiBlockType InBlockType = EMultiBlockType::MenuEntry)
	{
		for (const TSharedRef<const FMultiBlock>& Block : InWidget->GetMultiBox()->GetBlocks())
		{
			if (Block->GetType() == InBlockType && (InEntryName.IsNone() || Block->GetExtensionHook() == InEntryName))
			{
				return &Block->GetDirectActions();
			}
		}
		return nullptr;
	}

	static TStrongObjectPtr<UCharacterViewportProfileConfig> MakeViewportProfileTestConfig()
	{
		TStrongObjectPtr<UCharacterViewportProfileConfig> Config(NewObject<UCharacterViewportProfileConfig>());
		FCharacterEditViewportProfile& DefaultProfile = Config->Profiles.AddDefaulted_GetRef();
		DefaultProfile.ProfileName = TEXT("Default");
		DefaultProfile.DisplayName = FText::FromString(TEXT("Default Profile"));
		Config->DefaultProfileName = DefaultProfile.ProfileName;

		FCharacterEditViewportProfile& ReducedProfile = Config->Profiles.AddDefaulted_GetRef();
		ReducedProfile.ProfileName = TEXT("Reduced");
		ReducedProfile.bOverrideScreenPercentage = true;
		ReducedProfile.ScreenPercentage = 70;
		ReducedProfile.bOverrideTransmissionForAllLights = true;
		ReducedProfile.bTransmissionForAllLights = false;
		ReducedProfile.PostProcessSettings.bOverride_BloomIntensity = true;
		ReducedProfile.PostProcessSettings.BloomIntensity = 0.0f;
		FEngineShowFlagsSetting& ShowFlag = ReducedProfile.ShowFlagSettings.AddDefaulted_GetRef();
		ShowFlag.ShowFlagName = TEXT("Tonemapper");
		ShowFlag.Enabled = false;
		return Config;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportProfileLifecycleTest, "CharacterEditTools.ViewportProfile.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportProfileLifecycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	FScopedViewportProfileTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}
	FViewportProfileTestController FirstController;
	FViewportProfileTestController SecondController;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportProfileTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	Params.InitialState.ActiveProfileName = TEXT("MissingSavedProfile");
	if (!TestTrue(TEXT("Initialize config"), Tool->Initialize(Params)))
	{
		return false;
	}

	TArray<FName> Events;
	Tool->OnChanged.AddLambda([&Events](FConstStructView)
	{
		Events.Add(TEXT("Changed"));
	});
	Tool->OnCommitted.AddLambda([&Events](FConstStructView)
	{
		Events.Add(TEXT("Committed"));
	});

	TestEqual(TEXT("Missing saved selection falls back to default"), Tool->GetState().ActiveProfileName, FName(TEXT("Default")));
	TestEqual(TEXT("Profiles retain config order"), Tool->GetProfiles()[1].ProfileName, FName(TEXT("Reduced")));
	TestEqual(TEXT("Default display text"), Tool->GetActiveDisplayName().ToString(), FString(TEXT("Default Profile")));
	TestFalse(TEXT("Initially detached"), Tool->HasViewportController());

	Tool->SetViewportController(&FirstController);
	TestTrue(TEXT("Controller attached"), Tool->HasViewportController());
	TestEqual(TEXT("Attach applies default"), FirstController.LastProfile.ProfileName, FName(TEXT("Default")));
	TestEqual(TEXT("Attach applies config boost"), FirstController.StreamingBoost, 5);
	TestEqual(TEXT("Attach changes without committing"), Events.Num(), 1);
	Events.Reset();

	TestFalse(TEXT("Reject unavailable profile"), Tool->SetActiveProfile(TEXT("Unknown")));
	TestEqual(TEXT("Rejected selection has no events"), Events.Num(), 0);
	TestTrue(TEXT("Select reduced profile"), Tool->SetActiveProfile(TEXT("Reduced")));
	TestTrue(TEXT("Changed precedes Committed"), Events == TArray<FName>({ TEXT("Changed"), TEXT("Committed") }));
	TestEqual(TEXT("Selected profile passed to controller"), FirstController.LastProfile.ProfileName, FName(TEXT("Reduced")));
	TestTrue(TEXT("Screen percentage override passed through"), FirstController.LastProfile.bOverrideScreenPercentage);
	TestEqual(TEXT("Screen percentage passed through"), FirstController.LastProfile.ScreenPercentage, 70);
	TestTrue(TEXT("Transmission override passed through"), FirstController.LastProfile.bOverrideTransmissionForAllLights);
	TestFalse(TEXT("Explicit transmission disable passed through"), FirstController.LastProfile.bTransmissionForAllLights);
	TestEqual(TEXT("Show flag overrides passed through"), FirstController.LastProfile.ShowFlagSettings.Num(), 1);
	TestTrue(TEXT("Post-process override passed through"), FirstController.LastProfile.PostProcessSettings.bOverride_BloomIntensity != 0);
	TestEqual(TEXT("Display name falls back to stable key"), Tool->GetActiveDisplayName().ToString(), FString(TEXT("Reduced")));
	Events.Reset();

	TestTrue(TEXT("Selecting current profile succeeds"), Tool->SetActiveProfile(TEXT("Reduced")));
	TestEqual(TEXT("Same selection is a no-op"), Events.Num(), 0);
	FCharacterEditViewportProfileState RestoredState;
	RestoredState.ActiveProfileName = TEXT("MissingRestoredProfile");
	Tool->SetState(RestoredState);
	TestEqual(TEXT("Restore falls back to default"), Tool->GetState().ActiveProfileName, FName(TEXT("Default")));
	TestEqual(TEXT("Restore changes without committing"), Events.Num(), 1);
	Events.Reset();

	Config->TextureStreamingBoost = 100;
	Tool->RefreshViewport();
	TestEqual(TEXT("Boost is clamped at application"), FirstController.StreamingBoost, 5);
	Config->TextureStreamingBoost = 0;
	Tool->RefreshViewport();
	TestEqual(TEXT("Boost lower clamp"), FirstController.StreamingBoost, 1);
	Config->TextureStreamingBoost = 3;
	Tool->SetViewportController(&SecondController);
	TestEqual(TEXT("Replacing controller restores previous viewport"), FirstController.NumRestores, 1);
	TestEqual(TEXT("New attachment receives shared boost"), SecondController.StreamingBoost, 3);
	Tool->SetViewportController(nullptr);
	TestEqual(TEXT("Detach restores new viewport"), SecondController.NumRestores, 1);
	TestFalse(TEXT("Controller detached"), Tool->HasViewportController());

	TestTrue(TEXT("Selection works without a viewport"), Tool->SetActiveProfile(TEXT("Reduced")));
	TestTrue(TEXT("Reset selects default"), Tool->ResetToDefaultProfile());
	Tool->SetViewportController(&SecondController);
	Events.Reset();
	Tool->Shutdown();
	TestEqual(TEXT("Shutdown restores attached viewport"), SecondController.NumRestores, 2);
	TestEqual(TEXT("Shutdown does not notify expired session listeners"), Events.Num(), 0);
	const int32 NumApplicationsBeforeUndo = SecondController.NumApplications;
	Tool->PostEditUndo();
	TestEqual(TEXT("Late undo cannot reach former controller"), SecondController.NumApplications, NumApplicationsBeforeUndo);
	TestEqual(TEXT("Late undo does not notify former listeners"), Events.Num(), 0);
	Tool->SetViewportController(&FirstController);
	TestFalse(TEXT("Shutdown tool cannot attach again"), Tool->HasViewportController());
	TestFalse(TEXT("Shutdown tool cannot select"), Tool->SetActiveProfile(TEXT("Reduced")));
	Tool->Shutdown();
	TestEqual(TEXT("Shutdown is idempotent"), SecondController.NumRestores, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportProfileValidationTest, "CharacterEditTools.ViewportProfile.Validation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportProfileValidationTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportProfileTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	AddExpectedError(TEXT("Viewport profile tool:"), EAutomationExpectedErrorFlags::Contains, 5);
	TestFalse(TEXT("Null config rejected"), Tool->Initialize(Params));
	Params.Config = Config.Get();
	Config->Profiles[1].ProfileName = Config->Profiles[0].ProfileName;
	TestFalse(TEXT("Duplicate keys rejected"), Tool->Initialize(Params));
	Config->Profiles[1].ProfileName = NAME_None;
	TestFalse(TEXT("Empty key rejected"), Tool->Initialize(Params));
	Config->Profiles[1].ProfileName = TEXT("Reduced");
	Config->DefaultProfileName = TEXT("Missing");
	TestFalse(TEXT("Invalid default rejected"), Tool->Initialize(Params));
	Config->DefaultProfileName = TEXT("Default");
	TestTrue(TEXT("Valid config initializes"), Tool->Initialize(Params));
	TestFalse(TEXT("Reinitialization rejected"), Tool->Initialize(Params));
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportProfileUndoTest, "CharacterEditTools.ViewportProfile.UndoRedo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportProfileUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	if (!TestNotNull(TEXT("Editor transaction host available"), GEditor))
	{
		return false;
	}
	FScopedViewportProfileTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}
	FViewportProfileTestController Controller;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportProfileTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	if (!TestTrue(TEXT("Initialize config"), Tool->Initialize(Params)))
	{
		return false;
	}

	Tool->SetViewportController(&Controller);
	TArray<FName> Events;
	Tool->OnChanged.AddLambda([&Events](FConstStructView)
	{
		Events.Add(TEXT("Changed"));
	});
	Tool->OnCommitted.AddLambda([&Events](FConstStructView)
	{
		Events.Add(TEXT("Committed"));
	});
	TestTrue(TEXT("Commit selection"), Tool->SetActiveProfile(TEXT("Reduced")));
	Events.Reset();
	TestTrue(TEXT("Undo selection"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo restores state"), Tool->GetState().ActiveProfileName, FName(TEXT("Default")));
	TestEqual(TEXT("Undo reapplies default"), Controller.LastProfile.ProfileName, FName(TEXT("Default")));
	TestTrue(TEXT("Undo changes before re-mirroring"), Events == TArray<FName>({ TEXT("Changed"), TEXT("Committed") }));
	TestTrue(TEXT("Undo retains attached controller"), Tool->HasViewportController());
	TestTrue(TEXT("Undo retains config"), Tool->GetConfig() == Config.Get());
	Events.Reset();
	TestTrue(TEXT("Redo selection"), GEditor->RedoTransaction());
	TestEqual(TEXT("Redo restores state"), Tool->GetState().ActiveProfileName, FName(TEXT("Reduced")));
	TestEqual(TEXT("Redo reapplies reduced profile"), Controller.LastProfile.ProfileName, FName(TEXT("Reduced")));
	TestTrue(TEXT("Redo changes before re-mirroring"), Events == TArray<FName>({ TEXT("Changed"), TEXT("Committed") }));
	Tool->Shutdown();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportProfileToolbarTest, "CharacterEditTools.ViewportProfile.Toolbar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportProfileToolbarTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	FScopedViewportProfileTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}
	FViewportProfileTestController Controller;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportProfileTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	if (!TestTrue(TEXT("Initialize tool"), Tool->Initialize(Params)))
	{
		return false;
	}

	const FToolMenuEntry ToolbarEntry = UE::CharacterEdit::Viewport::CreateViewportProfileSubmenu(Tool.Get());
	const FToolMenuContext Context;
	const TStrongObjectPtr<UToolMenu> ToolbarMenu(NewObject<UToolMenu>());
	ToolbarMenu->MenuType = EMultiBoxType::SlimHorizontalToolBar;
	ToolbarMenu->AddSection(TEXT("Profiles")).AddEntry(ToolbarEntry);
	const TSharedRef<SMultiBoxWidget> ToolbarWidget = StaticCastSharedRef<SMultiBoxWidget>(UToolMenus::Get()->GenerateWidget(ToolbarMenu.Get()));
	const FUIAction* ToolbarAction = FindInlineMenuAction(ToolbarWidget, NAME_None, EMultiBlockType::ToolBarComboButton);
	if (!TestNotNull(TEXT("Toolbar action available"), ToolbarAction))
	{
		Tool->Shutdown();
		return false;
	}
	TestTrue(TEXT("Initialized tool enables toolbar without a viewport"), ToolbarAction->CanExecute());
	TestEqual(TEXT("Live toolbar label"), ToolbarEntry.Label.Get().ToString(), FString(TEXT("Default Profile")));

	const TStrongObjectPtr<UToolMenu> Menu(NewObject<UToolMenu>());
	UE::CharacterEdit::Viewport::PopulateViewportProfileMenu(Menu.Get(), Tool.Get());
	const FToolMenuSection* Section = Menu->FindSection(TEXT("ViewportProfiles"));
	if (!TestNotNull(TEXT("Profile menu section exists"), Section)
		|| !TestEqual(TEXT("Two profile entries"), Section->Blocks.Num(), 2))
	{
		Tool->Shutdown();
		return false;
	}
	TestEqual(TEXT("Default first"), Section->Blocks[0].Name, FName(TEXT("Default")));
	TestEqual(TEXT("Reduced second"), Section->Blocks[1].Name, FName(TEXT("Reduced")));
	TestEqual(TEXT("Display name used"), Section->Blocks[0].Label.Get().ToString(), FString(TEXT("Default Profile")));
	TestEqual(TEXT("Empty display name uses key"), Section->Blocks[1].Label.Get().ToString(), FString(TEXT("Reduced")));
	TestTrue(TEXT("Profile entries are radio buttons"), Section->Blocks[1].UserInterfaceActionType == EUserInterfaceActionType::RadioButton);
	TestTrue(TEXT("Default initially checked"), Section->Blocks[0].GetCheckState(Context) == ECheckBoxState::Checked);
	const TSharedRef<SMultiBoxWidget> PickerWidget = StaticCastSharedRef<SMultiBoxWidget>(UToolMenus::Get()->GenerateWidget(Menu.Get()));
	const FUIAction* ReducedAction = FindInlineMenuAction(PickerWidget, TEXT("Reduced"));
	if (!TestNotNull(TEXT("Selection action exists"), ReducedAction))
	{
		Tool->Shutdown();
		return false;
	}
	Tool->SetViewportController(&Controller);
	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&NumCommits](FConstStructView)
	{
		++NumCommits;
	});
	TestTrue(TEXT("Radio action selects profile"), ReducedAction->Execute());
	const int32 NumApplications = Controller.NumApplications;
	TestTrue(TEXT("Reselecting current profile succeeds"), ReducedAction->Execute());
	TestEqual(TEXT("Reselecting reapplies viewport settings"), Controller.NumApplications, NumApplications + 1);
	TestEqual(TEXT("Reselecting does not commit again"), NumCommits, 1);
	TestEqual(TEXT("Selection forwarded to tool"), Tool->GetState().ActiveProfileName, FName(TEXT("Reduced")));
	TestEqual(TEXT("Label updates without rebuilding toolbar"), ToolbarEntry.Label.Get().ToString(), FString(TEXT("Reduced")));
	TestTrue(TEXT("Checked state updates live"), Section->Blocks[1].GetCheckState(Context) == ECheckBoxState::Checked);
	Tool->SetState(FCharacterEditViewportProfileState());
	TestEqual(TEXT("State restore updates label"), ToolbarEntry.Label.Get().ToString(), FString(TEXT("Default Profile")));
	TestTrue(TEXT("State restore updates radio checks"), Section->Blocks[0].GetCheckState(Context) == ECheckBoxState::Checked);

	const TStrongObjectPtr<UCharacterViewportProfileConfig> ReplacementConfig = MakeViewportProfileTestConfig();
	ReplacementConfig->Profiles[0].DisplayName = FText::FromString(TEXT("Replacement Default"));
	ReplacementConfig->Profiles[1].ProfileName = TEXT("Alternate");
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> ReplacementTool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		ReplacementTool->Shutdown();
	};
	Params.Config = ReplacementConfig.Get();
	TestTrue(TEXT("Initialize replacement tool"), ReplacementTool->Initialize(Params));
	const FToolMenuEntry ReplacementToolbarEntry = UE::CharacterEdit::Viewport::CreateViewportProfileSubmenu(ReplacementTool.Get());
	TestEqual(TEXT("New toolbar entry uses replacement tool"), ReplacementToolbarEntry.Label.Get().ToString(), FString(TEXT("Replacement Default")));
	TestEqual(TEXT("Original toolbar remains bound to original tool"), ToolbarEntry.Label.Get().ToString(), FString(TEXT("Default Profile")));
	TestTrue(TEXT("Open menu remains bound to its original tool"), ReducedAction->CanExecute());
	TestTrue(TEXT("Open menu selects on its original tool"), ReducedAction->Execute());
	TestEqual(TEXT("Original tool receives open-menu selection"), Tool->GetState().ActiveProfileName, FName(TEXT("Reduced")));
	TestEqual(TEXT("Replacement tool is not changed by old menu"), ReplacementTool->GetState().ActiveProfileName, FName(TEXT("Default")));

	const TStrongObjectPtr<UToolMenu> ReplacementMenu(NewObject<UToolMenu>());
	ReplacementToolbarEntry.SubMenuData.ConstructMenu.NewToolMenu.Execute(ReplacementMenu.Get());
	const FToolMenuSection* ReplacementSection = ReplacementMenu->FindSection(TEXT("ViewportProfiles"));
	if (TestNotNull(TEXT("Reopened menu uses replacement tool"), ReplacementSection)
		&& TestEqual(TEXT("Replacement has two profile entries"), ReplacementSection->Blocks.Num(), 2))
	{
		TestEqual(TEXT("Reopened menu lists replacement profiles"), ReplacementSection->Blocks[1].Name, FName(TEXT("Alternate")));
	}
	ReplacementTool->Shutdown();
	TestTrue(TEXT("Replacement shutdown leaves original toolbar usable"), ToolbarAction->CanExecute());
	TestTrue(TEXT("Replacement shutdown leaves original menu usable"), ReducedAction->CanExecute());
	TestEqual(TEXT("Replacement shutdown restores its placeholder label"), ReplacementToolbarEntry.Label.Get().ToString(), FString(TEXT("Viewport Profile")));
	Tool->Shutdown();
	TestFalse(TEXT("Original tool shutdown disables its toolbar"), ToolbarAction->CanExecute());
	TestFalse(TEXT("Original tool shutdown disables its menu"), ReducedAction->CanExecute());
	TestEqual(TEXT("Original tool shutdown restores placeholder label"), ToolbarEntry.Label.Get().ToString(), FString(TEXT("Viewport Profile")));
	const TStrongObjectPtr<UToolMenu> EmptyMenu(NewObject<UToolMenu>());
	ToolbarEntry.SubMenuData.ConstructMenu.NewToolMenu.Execute(EmptyMenu.Get());
	TestTrue(TEXT("Unavailable toolbar tool does not populate a menu"), EmptyMenu->Sections.IsEmpty());

	const TStrongObjectPtr<UToolMenu> ShowMenu(NewObject<UToolMenu>());
	FToolMenuSection& ShowSection = ShowMenu->AddSection(TEXT("Viewport"));
	UE::CharacterEdit::Viewport::AddShowFlagsSubmenu(ShowSection);
	TestEqual(TEXT("Native Show dropdown added"), ShowSection.Blocks.Num(), 1);
	TestEqual(TEXT("Native Show entry key"), ShowSection.Blocks[0].Name, FName(TEXT("Show")));
	TestTrue(TEXT("Show entry is a submenu"), ShowSection.Blocks[0].IsSubMenu());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportProfileResetTest, "CharacterEditTools.ViewportProfile.Reset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportProfileResetTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	FViewportProfileTestController Controller;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportProfileTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	Params.InitialState.ActiveProfileName = TEXT("Reduced");
	if (!TestTrue(TEXT("Initialize non-default profile"), Tool->Initialize(Params)))
	{
		return false;
	}
	TestFalse(TEXT("Detached tool has no viewport changes to reset"), Tool->HasViewportProfileChanges());
	Tool->SetViewportController(&Controller);
	TestFalse(TEXT("Newly applied non-default profile is unchanged"), Tool->HasViewportProfileChanges());
	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&NumCommits](FConstStructView)
	{
		++NumCommits;
	});
	Controller.LastProfile.PostProcessSettings.BloomIntensity = 2.5f;
	Controller.LastProfile.ScreenPercentage = 40;
	Controller.LastProfile.ShowFlagSettings[0].Enabled = true;
	Controller.bHasProfileChanges = true;
	TestTrue(TEXT("Controller divergence enables reset"), Tool->HasViewportProfileChanges());
	const int32 NumApplicationsBeforeReset = Controller.NumApplications;
	Tool->RefreshViewport();
	TestEqual(TEXT("Reset reapplies selected profile"), Controller.NumApplications, NumApplicationsBeforeReset + 1);
	TestEqual(TEXT("Reset keeps the selected profile key"), Tool->GetState().ActiveProfileName, FName(TEXT("Reduced")));
	TestEqual(TEXT("Reset applies Reduced rather than configured Default"), Controller.LastProfile.ProfileName, FName(TEXT("Reduced")));
	TestEqual(TEXT("Reset restores authored post process"), Controller.LastProfile.PostProcessSettings.BloomIntensity, Config->Profiles[1].PostProcessSettings.BloomIntensity);
	TestEqual(TEXT("Reset restores authored screen percentage"), Controller.LastProfile.ScreenPercentage, Config->Profiles[1].ScreenPercentage);
	TestFalse(TEXT("Reset restores authored show-flag value"), Controller.LastProfile.ShowFlagSettings[0].Enabled);
	TestFalse(TEXT("Reset restores authored transmission value"), Controller.LastProfile.bTransmissionForAllLights);
	TestEqual(TEXT("Reset does not commit a selection change"), NumCommits, 0);
	TestFalse(TEXT("Reset clears controller divergence"), Tool->HasViewportProfileChanges());
	TestEqual(TEXT("Reset does not edit profile definitions"), Config->Profiles[1].PostProcessSettings.BloomIntensity, 0.0f);
	Controller.bHasProfileChanges = true;
	Tool->SetViewportController(nullptr);
	TestFalse(TEXT("Detach disables change detection"), Tool->HasViewportProfileChanges());
	Tool->Shutdown();
	TestFalse(TEXT("Shutdown disables change detection"), Tool->HasViewportProfileChanges());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportPostProcessTest, "CharacterEditTools.ViewportProfile.PostProcess",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportPostProcessTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	if (!TestNotNull(TEXT("Editor transaction host available"), GEditor))
	{
		return false;
	}
	FScopedViewportProfileTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}
	FViewportProfileTestController Controller;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportProfileTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	Params.InitialState.ActiveProfileName = TEXT("Reduced");
	if (!TestTrue(TEXT("Initialize selected profile"), Tool->Initialize(Params)))
	{
		return false;
	}
	Tool->SetViewportController(&Controller);
	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&NumCommits](FConstStructView)
	{
		++NumCommits;
	});
	FPostProcessSettings EditedSettings = Tool->GetPostProcessSettings();
	EditedSettings.BloomIntensity = 2.5f;
	const int32 NumFullApplications = Controller.NumApplications;
	Tool->SetPostProcessSettings(EditedSettings);
	TestEqual(TEXT("Post-process edit applies only post processing"), Controller.NumApplications, NumFullApplications);
	TestEqual(TEXT("Edited bloom reaches the viewport"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);
	TestEqual(TEXT("Authored profile stays unchanged"), Config->Profiles[1].PostProcessSettings.BloomIntensity, 0.0f);
	TestEqual(TEXT("Serialized state remains the selected key"), Tool->GetState().ActiveProfileName, FName(TEXT("Reduced")));
	TestTrue(TEXT("Edited post process enables reset"), Tool->HasViewportProfileChanges());
	TestTrue(TEXT("Undo preview edit"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo restores authored bloom"), Tool->GetPostProcessSettings().BloomIntensity, 0.0f);
	TestEqual(TEXT("Undo updates rendering"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 0.0f);
	TestEqual(TEXT("Undo preserves other viewport edits"), Controller.NumApplications, NumFullApplications);
	TestFalse(TEXT("Undo clears post-process divergence"), Tool->HasViewportProfileChanges());
	TestTrue(TEXT("Redo preview edit"), GEditor->RedoTransaction());
	TestEqual(TEXT("Redo restores edited bloom"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);
	TestEqual(TEXT("Preview edit and undo/redo never commit character state"), NumCommits, 0);

	const int32 NumTransactionsBeforeReset = GEditor->Trans->GetQueueLength();
	Tool->RefreshViewport();
	TestEqual(TEXT("Reset records a separate transaction"), GEditor->Trans->GetQueueLength(), NumTransactionsBeforeReset + 1);
	TestEqual(TEXT("Reset restores authored bloom"), Tool->GetPostProcessSettings().BloomIntensity, 0.0f);
	const int32 NumFullApplicationsAfterReset = Controller.NumApplications;
	TestTrue(TEXT("Undo reset"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo reset restores the preview edit"), Tool->GetPostProcessSettings().BloomIntensity, 2.5f);
	TestEqual(TEXT("Undo reset updates rendering"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);
	TestEqual(TEXT("Undo reset preserves selection"), Tool->GetActiveProfileName(), FName(TEXT("Reduced")));
	TestEqual(TEXT("Undo reset does not reapply unrelated viewport settings"), Controller.NumApplications, NumFullApplicationsAfterReset);
	TestTrue(TEXT("Undo original preview edit after undoing reset"), GEditor->UndoTransaction());
	TestEqual(TEXT("Undo original edit restores authored bloom"), Tool->GetPostProcessSettings().BloomIntensity, 0.0f);
	TestTrue(TEXT("Redo original preview edit"), GEditor->RedoTransaction());
	TestEqual(TEXT("Redo original edit restores edited bloom"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);
	TestTrue(TEXT("Redo reset"), GEditor->RedoTransaction());
	TestEqual(TEXT("Redo reset restores authored bloom in the tool"), Tool->GetPostProcessSettings().BloomIntensity, 0.0f);
	TestEqual(TEXT("Redo reset restores authored bloom in the viewport"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 0.0f);
	TestFalse(TEXT("Redo reset clears preview changes"), Tool->HasViewportProfileChanges());
	const int32 NumTransactionsAfterReset = GEditor->Trans->GetQueueLength();
	Tool->RefreshViewport();
	TestEqual(TEXT("Clean reapply creates no transaction"), GEditor->Trans->GetQueueLength(), NumTransactionsAfterReset);
	TestEqual(TEXT("Reset and undo/redo never commit character state"), NumCommits, 0);
	TestEqual(TEXT("Reset leaves the authored profile unchanged"), Config->Profiles[1].PostProcessSettings.BloomIntensity, 0.0f);

	FStructProperty* Property = FindFProperty<FStructProperty>(Tool->GetClass(), TEXT("WorkingState"));
	if (!TestNotNull(TEXT("Editable working-state property exists"), Property))
	{
		Tool->Shutdown();
		return false;
	}
	Property->ContainerPtrToValuePtr<FCharacterEditViewportProfileWorkingState>(Tool.Get())->PostProcessSettings.BloomIntensity = 3.5f;
	FPropertyChangedEvent ChangeEvent(Property, EPropertyChangeType::ValueSet);
	Tool->PostEditChangeProperty(ChangeEvent);
	TestEqual(TEXT("Details property notification updates rendering"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 3.5f);
	Tool->RefreshViewport();
	TestEqual(TEXT("Reset restores selected profile in details"), Tool->GetPostProcessSettings().BloomIntensity, 0.0f);
	TestFalse(TEXT("Reset clears preview changes"), Tool->HasViewportProfileChanges());
	Tool->SetPostProcessSettings(EditedSettings);
	TestTrue(TEXT("Switch to default profile"), Tool->SetActiveProfile(TEXT("Default")));
	TestEqual(TEXT("Selection loads authored post process"), Tool->GetPostProcessSettings().BloomIntensity, Config->Profiles[0].PostProcessSettings.BloomIntensity);
	TestTrue(TEXT("Undo profile selection"), GEditor->UndoTransaction());
	TestEqual(TEXT("Selection undo restores prior preview edit"), Tool->GetPostProcessSettings().BloomIntensity, 2.5f);
	TestEqual(TEXT("Selection undo applies prior preview edit"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);

	Tool->Shutdown();
	const int32 NumApplicationsAfterShutdown = Controller.NumPostProcessApplications;
	Tool->SetPostProcessSettings(EditedSettings);
	TestEqual(TEXT("Shutdown blocks post-process dispatch"), Controller.NumPostProcessApplications, NumApplicationsAfterShutdown);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportShowFlagSettingsTest, "CharacterEditTools.ViewportProfile.ShowFlagSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportShowFlagSettingsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	FScopedViewportProfileTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}
	FViewportProfileTestController FirstController;
	FViewportProfileTestController SecondController;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportProfileTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	Params.InitialState.ActiveProfileName = TEXT("Reduced");
	if (!TestTrue(TEXT("Initialize selected profile"), Tool->Initialize(Params)))
	{
		return false;
	}
	Tool->SetViewportController(&FirstController);
	int32 NumChanges = 0;
	int32 NumCommits = 0;
	Tool->OnChanged.AddLambda([&NumChanges](FConstStructView)
	{
		++NumChanges;
	});
	Tool->OnCommitted.AddLambda([&NumCommits](FConstStructView)
	{
		++NumCommits;
	});
	FStructProperty* WorkingProperty = FindFProperty<FStructProperty>(Tool->GetClass(), TEXT("WorkingState"));
	if (!TestNotNull(TEXT("Working preview state is reflected for transactions"), WorkingProperty))
	{
		return false;
	}
	TestTrue(TEXT("Working preview state is transient"), WorkingProperty->HasAnyPropertyFlags(CPF_Transient));
	TestFalse(TEXT("Working preview state participates in transactions"), WorkingProperty->HasAnyPropertyFlags(CPF_NonTransactional));
	FArrayProperty* Property = FindFProperty<FArrayProperty>(WorkingProperty->Struct, TEXT("ShowFlagSettings"));
	if (!TestNotNull(TEXT("Working state groups show flags"), Property))
	{
		return false;
	}
	TestFalse(TEXT("Working flags do not add a details UI"), Property->HasAnyPropertyFlags(CPF_Edit));
	const FName CallableFunctionNames[] =
	{
		TEXT("GetShowFlagSettings"),
		TEXT("SetShowFlagSettings"),
		TEXT("SetShowFlagOverride"),
		TEXT("RemoveShowFlagOverride"),
		TEXT("TryGetEffectiveShowFlag"),
		TEXT("ResetShowFlagSettings")
	};
	for (const FName FunctionName : CallableFunctionNames)
	{
		const UFunction* Function = Tool->FindFunction(FunctionName);
		if (TestNotNull(*FString::Printf(TEXT("%s is reflected"), *FunctionName.ToString()), Function))
		{
			TestTrue(*FString::Printf(TEXT("%s is BlueprintCallable"), *FunctionName.ToString()), Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
		}
	}
	const int32 NumFullApplications = FirstController.NumApplications;
	const int32 NumPostProcessApplications = FirstController.NumPostProcessApplications;
	const int32 NumTransactions = GEditor->Trans->GetQueueLength();
	TestTrue(TEXT("Set a valid override"), Tool->SetShowFlagOverride(TEXT("Tonemapper"), true));
	TestEqual(TEXT("An edit creates one transaction"), GEditor->Trans->GetQueueLength(), NumTransactions + 1);
	TestEqual(TEXT("An edit broadcasts one change"), NumChanges, 1);
	TestEqual(TEXT("Flags-only edit does not reapply the full profile"), FirstController.NumApplications, NumFullApplications);
	TestEqual(TEXT("Flags-only edit preserves post processing"), FirstController.NumPostProcessApplications, NumPostProcessApplications);
	bool bEnabled = false;
	TestTrue(TEXT("Query effective viewport override"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestTrue(TEXT("Override reaches the viewport"), bEnabled);
	TestFalse(TEXT("Authored flag stays unchanged"), Config->Profiles[1].ShowFlagSettings[0].Enabled);
	TestTrue(TEXT("Working override enables Reset"), Tool->HasViewportProfileChanges());

	const int32 NumApplicationsAfterEdit = FirstController.NumShowFlagApplications;
	TestTrue(TEXT("Identical override is accepted"), Tool->SetShowFlagOverride(TEXT("Tonemapper"), true));
	TestTrue(TEXT("Identical list is accepted"), Tool->SetShowFlagSettings(Tool->GetShowFlagSettings()));
	TestFalse(TEXT("Unknown override is rejected"), Tool->SetShowFlagOverride(TEXT("NotARealViewportFlag"), true));
	TestFalse(TEXT("Empty override is rejected"), Tool->SetShowFlagOverride(FString(), true));
	TestFalse(TEXT("Unknown removal is rejected"), Tool->RemoveShowFlagOverride(TEXT("NotARealViewportFlag")));
	TArray<FEngineShowFlagsSetting> InvalidSettings = Tool->GetShowFlagSettings();
	FEngineShowFlagsSetting& InvalidSetting = InvalidSettings.AddDefaulted_GetRef();
	InvalidSetting.ShowFlagName = TEXT("NotARealViewportFlag");
	TestFalse(TEXT("Invalid list is rejected atomically"), Tool->SetShowFlagSettings(InvalidSettings));
	TestEqual(TEXT("Rejected list preserves working flags"), Tool->GetShowFlagSettings().Num(), 1);
	TestEqual(TEXT("No-op and invalid edits create no transaction"), GEditor->Trans->GetQueueLength(), NumTransactions + 1);
	TestEqual(TEXT("No-op and invalid edits broadcast no change"), NumChanges, 1);
	TestEqual(TEXT("No-op and invalid edits do not dispatch"), FirstController.NumShowFlagApplications, NumApplicationsAfterEdit);

	TArray<FEngineShowFlagsSetting> DuplicateSettings = Tool->GetShowFlagSettings();
	FEngineShowFlagsSetting& FirstFog = DuplicateSettings.AddDefaulted_GetRef();
	FirstFog.ShowFlagName = TEXT("Fog");
	FirstFog.Enabled = false;
	FEngineShowFlagsSetting& LastFog = DuplicateSettings.AddDefaulted_GetRef();
	LastFog.ShowFlagName = TEXT("Fog");
	LastFog.Enabled = true;
	TestTrue(TEXT("Duplicate list is normalized"), Tool->SetShowFlagSettings(DuplicateSettings));
	TestEqual(TEXT("Only one setting per flag remains"), Tool->GetShowFlagSettings().Num(), 2);
	TestTrue(TEXT("Query normalized Fog"), Tool->TryGetEffectiveShowFlag(TEXT("Fog"), bEnabled));
	TestTrue(TEXT("Last duplicate wins"), bEnabled);
	TArray<FEngineShowFlagsSetting> ReorderedSettings = Tool->GetShowFlagSettings();
	ReorderedSettings.Swap(0, 1);
	const int32 NumChangesBeforeReorder = NumChanges;
	const int32 NumTransactionsBeforeReorder = GEditor->Trans->GetQueueLength();
	TestTrue(TEXT("Reordered equivalent settings are accepted"), Tool->SetShowFlagSettings(ReorderedSettings));
	TestEqual(TEXT("Reordering broadcasts no change"), NumChanges, NumChangesBeforeReorder);
	TestEqual(TEXT("Reordering creates no transaction"), GEditor->Trans->GetQueueLength(), NumTransactionsBeforeReorder);
	TestTrue(TEXT("Remove a valid override"), Tool->RemoveShowFlagOverride(TEXT("Fog")));
	TestEqual(TEXT("Removal clears only the requested override"), Tool->GetShowFlagSettings().Num(), 1);
	const int32 NumChangesBeforeAbsentRemoval = NumChanges;
	TestTrue(TEXT("Removing an absent valid override is accepted"), Tool->RemoveShowFlagOverride(TEXT("Fog")));
	TestEqual(TEXT("Absent removal is a no-op"), NumChanges, NumChangesBeforeAbsentRemoval);

	TestTrue(TEXT("Attached controller receives callback"), static_cast<bool>(FirstController.ShowFlagOverrideChangedCallback));
	Tool->SetViewportController(&SecondController);
	TestFalse(TEXT("Replacement disconnects old callback"), static_cast<bool>(FirstController.ShowFlagOverrideChangedCallback));
	if (TestTrue(TEXT("Replacement receives callback"), static_cast<bool>(SecondController.ShowFlagOverrideChangedCallback)))
	{
		SecondController.ShowFlagOverrideChangedCallback(TEXT("Tonemapper"), false);
	}
	TestTrue(TEXT("Toolbar callback updates working value"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestFalse(TEXT("Toolbar callback reaches the viewport without recursion"), bEnabled);
	Tool->SetShowFlagOverride(TEXT("Tonemapper"), true);
	Tool->SetViewportController(nullptr);
	TestFalse(TEXT("Detach disconnects callback"), static_cast<bool>(SecondController.ShowFlagOverrideChangedCallback));
	TestTrue(TEXT("Detached query can read an explicit working override"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestTrue(TEXT("Detached working override is preserved"), bEnabled);
	TestTrue(TEXT("Detached working edit remains resettable"), Tool->HasViewportProfileChanges());
	Tool->ResetShowFlagSettings();
	TestFalse(TEXT("Detached reset restores authored overrides"), Tool->HasViewportProfileChanges());
	TestEqual(TEXT("Preview changes never commit character state"), NumCommits, 0);
	TestEqual(TEXT("Preview changes preserve serialized selection"), Tool->GetState().ActiveProfileName, FName(TEXT("Reduced")));
	TestEqual(TEXT("Preview changes preserve authored flag count"), Config->Profiles[1].ShowFlagSettings.Num(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterViewportShowFlagUndoTest, "CharacterEditTools.ViewportProfile.ShowFlagUndo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FCharacterViewportShowFlagUndoTest::RunTest(const FString& Parameters)
{
	using namespace UE::Character::Private;
	FScopedViewportProfileTestTransactionBuffer TransactionBuffer;
	if (!TestTrue(TEXT("Isolated editor transaction buffer available"), TransactionBuffer.IsValid()))
	{
		return false;
	}
	FViewportProfileTestController Controller;
	const TStrongObjectPtr<UCharacterViewportProfileConfig> Config = MakeViewportProfileTestConfig();
	const TStrongObjectPtr<UCharacterEditViewportProfileTool> Tool(NewObject<UCharacterEditViewportProfileTool>());
	ON_SCOPE_EXIT
	{
		Tool->Shutdown();
	};
	FCharacterEditViewportProfileToolInitParams Params;
	Params.Config = Config.Get();
	Params.InitialState.ActiveProfileName = TEXT("Reduced");
	if (!TestTrue(TEXT("Initialize selected profile"), Tool->Initialize(Params)))
	{
		return false;
	}
	Tool->SetViewportController(&Controller);
	int32 NumCommits = 0;
	Tool->OnCommitted.AddLambda([&NumCommits](FConstStructView)
	{
		++NumCommits;
	});
	FPostProcessSettings EditedPostProcess = Tool->GetPostProcessSettings();
	EditedPostProcess.BloomIntensity = 2.5f;
	Tool->SetPostProcessSettings(EditedPostProcess);
	TestTrue(TEXT("Edit working show flag"), Tool->SetShowFlagOverride(TEXT("Tonemapper"), true));
	const int32 NumFullApplications = Controller.NumApplications;
	bool bEnabled = false;
	TestTrue(TEXT("Undo show-flag edit"), GEditor->UndoTransaction());
	TestTrue(TEXT("Effective show flag is available"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestFalse(TEXT("Undo restores authored show flag"), bEnabled);
	TestEqual(TEXT("Undo flag edit preserves local post processing"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);
	TestEqual(TEXT("Undo flag edit does not apply unrelated settings"), Controller.NumApplications, NumFullApplications);
	TestTrue(TEXT("Redo show-flag edit"), GEditor->RedoTransaction());
	TestTrue(TEXT("Effective show flag is available"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestTrue(TEXT("Redo restores working show flag"), bEnabled);
	Tool->ResetShowFlagSettings();
	TestTrue(TEXT("Effective show flag is available"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestFalse(TEXT("Flags-only reset restores authored flag"), bEnabled);
	TestEqual(TEXT("Flags-only reset preserves local post processing"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);
	TestEqual(TEXT("Flags-only reset does not apply unrelated settings"), Controller.NumApplications, NumFullApplications);
	TestTrue(TEXT("Undo flags-only reset"), GEditor->UndoTransaction());
	TestTrue(TEXT("Effective show flag is available"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestTrue(TEXT("Undo flags-only reset restores working flag"), bEnabled);
	TestTrue(TEXT("Redo flags-only reset"), GEditor->RedoTransaction());
	TestTrue(TEXT("Effective show flag is available"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestFalse(TEXT("Redo flags-only reset restores authored flag"), bEnabled);
	Tool->SetShowFlagOverride(TEXT("Tonemapper"), true);
	Tool->RefreshViewport();
	TestTrue(TEXT("Effective show flag is available"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestFalse(TEXT("Full reset restores authored show flags"), bEnabled);
	TestEqual(TEXT("Full reset restores authored post processing"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 0.0f);
	TestEqual(TEXT("Full reset preserves selected non-default profile"), Tool->GetActiveProfileName(), FName(TEXT("Reduced")));
	TestTrue(TEXT("Undo full reset"), GEditor->UndoTransaction());
	TestTrue(TEXT("Effective show flag is available"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestTrue(TEXT("Undo full reset restores working show flags"), bEnabled);
	TestEqual(TEXT("Undo full reset restores local post processing"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);
	TestEqual(TEXT("Preview undo/reset never commits character state"), NumCommits, 0);
	TestTrue(TEXT("Switch profile"), Tool->SetActiveProfile(TEXT("Default")));
	TestTrue(TEXT("Undo profile switch"), GEditor->UndoTransaction());
	TestTrue(TEXT("Effective show flag is available"), Tool->TryGetEffectiveShowFlag(TEXT("Tonemapper"), bEnabled));
	TestTrue(TEXT("Profile undo restores previous working show flags"), bEnabled);
	TestEqual(TEXT("Profile undo restores previous local post processing"), Controller.LastProfile.PostProcessSettings.BloomIntensity, 2.5f);
	TestEqual(TEXT("Selection and selection undo commit only selection changes"), NumCommits, 2);
	Tool->Shutdown();
	const int32 NumFlagApplicationsAfterShutdown = Controller.NumShowFlagApplications;
	const int32 NumApplicationsAfterShutdown = Controller.NumApplications;
	TestFalse(TEXT("Shutdown disconnects toolbar callback"), static_cast<bool>(Controller.ShowFlagOverrideChangedCallback));
	TestTrue(TEXT("Late undo retained by transaction buffer is safe"), GEditor->UndoTransaction());
	TestEqual(TEXT("Late undo never dispatches flags after shutdown"), Controller.NumShowFlagApplications, NumFlagApplicationsAfterShutdown);
	TestEqual(TEXT("Late undo never reapplies profile after shutdown"), Controller.NumApplications, NumApplicationsAfterShutdown);
	TestFalse(TEXT("Shutdown rejects show-flag edits"), Tool->SetShowFlagOverride(TEXT("Tonemapper"), false));
	return true;
}

#endif
