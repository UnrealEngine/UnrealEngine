// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayerInputDebuggerModule.h"

#include "InputDebugUIExtensions.h"
#include "SPlayerInputDebuggerPanel.h"

#include "Editor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "GenericPlatform/InputDeviceMappingPolicy.h"
#include "Modules/ModuleManager.h"
#include "SEnumCombo.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ToolMenus.h"
#include "UObject/UnrealType.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "FPlayerInputDebuggerModule"

static const FName PlayerInputDebuggerTabName("PlayerInputDebugger");

namespace UE::PlayerInputDebugger::Private
{
	// Opens the asset behind a path coming from a capture record. Records carry
	// class paths for Blueprint-instanced objects (cooked builds have no
	// ClassGeneratedBy), so generated classes are resolved back to their
	// Blueprint here, where editor-only data is available.
	static void NavigateToAsset(const FSoftObjectPath& AssetPath)
	{
		UObject* Object = AssetPath.TryLoad();
		if (!Object)
		{
			return;
		}

		if (const UClass* Class = Cast<UClass>(Object))
		{
			Object = Class->ClassGeneratedBy;
			if (!Object)
			{
				return;
			}
		}

		if (GEditor)
		{
			if (UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>())
			{
				AssetEditorSubsystem->OpenEditorForAsset(Object);
			}
		}
	}

	// PIE device-mapping-policy simulation controls, hosted by the Input Devices
	// tab. Editor-only: drives ULevelEditorPlaySettings.
	static TSharedRef<SWidget> MakeDeviceMappingPolicySimulationWidget()
	{
		return SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([]() -> ECheckBoxState
				{
					const ULevelEditorPlaySettings* Settings = GetDefault<ULevelEditorPlaySettings>();
					return Settings->IsSimulateDeviceMappingPolicy() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([](ECheckBoxState NewState)
				{
					ULevelEditorPlaySettings* Settings = GetMutableDefault<ULevelEditorPlaySettings>();
					if (FBoolProperty* Prop = FindFProperty<FBoolProperty>(ULevelEditorPlaySettings::StaticClass(),
						FName(TEXT("bSimulateDeviceMappingPolicy"))))
					{
						Prop->SetPropertyValue_InContainer(Settings, NewState == ECheckBoxState::Checked);
						FPropertyChangedEvent Event(Prop, EPropertyChangeType::ValueSet);
						Settings->PostEditChangeProperty(Event);
						Settings->SaveConfig();
					}
				})
				[
					SNew(STextBlock)
					.Text(LOCTEXT("SimulatePolicyLabel", "Simulate Device Mapping Policy:"))
					.ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f))
				]
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SEnumComboBox, StaticEnum<EInputDeviceMappingPolicy>())
				.CurrentValue_Lambda([]() -> int32
				{
					return (int32)GetDefault<ULevelEditorPlaySettings>()->GetSimulatedDeviceMappingPolicy();
				})
				.OnEnumSelectionChanged_Lambda([](int32 NewValue, ESelectInfo::Type)
				{
					ULevelEditorPlaySettings* Settings = GetMutableDefault<ULevelEditorPlaySettings>();
					if (FEnumProperty* Prop = FindFProperty<FEnumProperty>(ULevelEditorPlaySettings::StaticClass(),
						FName(TEXT("SimulatedDeviceMappingPolicy"))))
					{
						void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Settings);
						Prop->GetUnderlyingProperty()->SetIntPropertyValue(ValuePtr, (int64)NewValue);
						FPropertyChangedEvent Event(Prop, EPropertyChangeType::ValueSet);
						Settings->PostEditChangeProperty(Event);
						Settings->SaveConfig();
					}
				})
				.IsEnabled_Lambda([]() -> bool
				{
					return GetDefault<ULevelEditorPlaySettings>()->IsSimulateDeviceMappingPolicy();
				})
			];
	}
}

void FPlayerInputDebuggerModule::StartupModule()
{
	MenusStartupHandle = UToolMenus::RegisterStartupCallback(
		FSimpleMulticastDelegate::FDelegate::CreateRaw(this, &FPlayerInputDebuggerModule::RegisterMenus));
}

void FPlayerInputDebuggerModule::ShutdownModule()
{
	UToolMenus::UnRegisterStartupCallback(MenusStartupHandle);
	UToolMenus::UnRegisterStartupCallback(this);

	if (UToolMenus* ToolMenus = UToolMenus::TryGet())
	{
		ToolMenus->UnregisterOwnerByName("PlayerInputDebugger");
	}

	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(PlayerInputDebuggerTabName);
}

void FPlayerInputDebuggerModule::RegisterMenus()
{
	FToolMenuOwnerScoped OwnerScoped("PlayerInputDebugger");

	const IWorkspaceMenuStructure& MenuStructure = WorkspaceMenu::GetMenuStructure();

	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(
		PlayerInputDebuggerTabName,
		FOnSpawnTab::CreateRaw(this, &FPlayerInputDebuggerModule::SpawnTab))
		.SetDisplayName(LOCTEXT("TabTitle", "Player Input Debugger"))
		.SetTooltipText(LOCTEXT("TabTooltip", "Open the Player Input Debugger window to inspect input events, connected devices, and Enhanced Input state — locally or on a remote client."))
		.SetGroup(MenuStructure.GetDeveloperToolsDebugCategory())
		.SetIcon(FSlateIcon("EnhancedInputEditor", "EnhancedInputIcon_Small"));
}

TSharedRef<SDockTab> FPlayerInputDebuggerModule::SpawnTab(const FSpawnTabArgs& Args)
{
	using namespace UE::PlayerInputDebugger::Private;

	FInputDebugUIExtensions Extensions;
	Extensions.OnNavigateToAsset.BindStatic(&NavigateToAsset);
	Extensions.MakeDevicesTabExtensionWidget.BindStatic(&MakeDeviceMappingPolicySimulationWidget);
	Extensions.LayoutIniFileName = GEditorLayoutIni;

	// The nomad tab must exist before SPlayerInputDebuggerPanel is constructed
	// because it needs to pass itself to FGlobalTabmanager::NewTabManager to
	// create the local tab manager that drives the dockable sub-tabs.
	TSharedRef<SDockTab> NomadTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab);

	NomadTab->SetContent(
		SNew(SPlayerInputDebuggerPanel)
		.ParentTab(NomadTab)
		.Extensions(Extensions)
		.bAutoConnectToLocalInstance(true)
	);

	return NomadTab;
}

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FPlayerInputDebuggerModule, PlayerInputDebugger)
