// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySkeletalAnimation.h"
#include "PropertyEditorModule.h"
#include "SkeletalAnimationCustomization.h"
#include "SkeletalMeshDefaultModifiersCustomization.h"
#include "PersonaModule.h"
#include "VerseModifierEditorModule.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackEntry.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "Modules/ModuleManager.h"
#include "EntityProxySkeletonModifier.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "SSimpleButton.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "EntitySkeletalAnimationEditor"

// Internal-only while the feature is under review. The modifier stays fully functional either way.
static TAutoConsoleVariable<bool> CVarEnableProxySkeletonModifierUI(
	TEXT("SceneGraph.ProxySkeletonModifier.EnableUI"),
	false,
	TEXT("Show the Proxy Skeleton button in the skeletal-animation modifier picker."));

class FEntitySkeletalAnimationEditorModule : public IModuleInterface
{
	/** IModuleInterface implementation */
	virtual void StartupModule() override
	{
		// Register the skeletal-animation picker as the modifier picker for skeleton-backed modifier stacks.
		FVerseModifierEditorModule& VerseModifierEditorModule = FModuleManager::LoadModuleChecked<FVerseModifierEditorModule>("VerseModifierEditor");

		VerseModifierEditorModule.RegisterModifierPickerFactory(UEntitySkeletonModifierStackImpl::StaticClass(),
			FOnGetModifierPicker::CreateLambda([](FOnModifierClassPicked OnModifierClassPicked) -> TSharedRef<SWidget>
			{
				TSharedRef<SVerticalBox> PickerBox = SNew(SVerticalBox);

				// Native modifiers (proxy_skeleton_modifier) have no backing asset, so they are explicit
				// commands above the asset-driven skeletal_animation picker. CVar-gated while internal-only.
				if (CVarEnableProxySkeletonModifierUI.GetValueOnGameThread())
				{
					PickerBox->AddSlot()
						.AutoHeight()
						.Padding(4.0f, 4.0f, 4.0f, 0.0f)
						[
							SNew(SSimpleButton)
							.Text(LOCTEXT("ProxySkeleton", "Proxy Skeleton"))
							.ToolTipText(LOCTEXT("ProxySkeletonTooltip", "Follow the skeletal animation of another entity's mesh, so this mesh follows it. Set the Source entity on the new entry."))
							.OnClicked_Lambda([OnModifierClassPicked]()
							{
								FSlateApplication::Get().DismissAllMenus();
								OnModifierClassPicked.ExecuteIfBound(verse::proxy_skeleton_modifier::StaticClass());
								return FReply::Handled();
							})
						];
				}

				PickerBox->AddSlot()
					.FillHeight(1.0f)
					[
						FSkeletalAnimationCustomization::MakeSkeletalAnimationPicker(FOnSkeletalAnimationClassPicked::CreateLambda([OnModifierClassPicked](TSubclassOf<verse::skeletal_animation> InClass)
							{
								OnModifierClassPicked.ExecuteIfBound(InClass);
							}))
					];

				return PickerBox;
			}));

		FPersonaModule& PersonaModule = FModuleManager::LoadModuleChecked<FPersonaModule>("Persona");
		FPersonaModule::FOnCustomizeMeshDetails MeshDetailsDelegate = FPersonaModule::FOnCustomizeMeshDetails::CreateStatic(&FSkeletalMeshDefaultModifiersCustomization::OnCustomizeMeshDetails);
		MeshDetailsDelegateHandle = MeshDetailsDelegate.GetHandle();
		PersonaModule.GetCustomizeMeshDetailsDelegates().Add(MeshDetailsDelegate);
	}

	virtual void ShutdownModule() override
	{
		if (FPersonaModule* PersonaModule = FModuleManager::GetModulePtr<FPersonaModule>("Persona"))
		{
			PersonaModule->GetCustomizeMeshDetailsDelegates().RemoveAll(
				[this](const FPersonaModule::FOnCustomizeMeshDetails& Delegate){ return Delegate.GetHandle() == MeshDetailsDelegateHandle; });
		}

		if (FVerseModifierEditorModule* VerseModifierEditorModule = FModuleManager::GetModulePtr<FVerseModifierEditorModule>("VerseModifierEditor"))
		{
			VerseModifierEditorModule->UnregisterModifierPickerFactory(UEntitySkeletonModifierStackImpl::StaticClass());
		}
	}

	FDelegateHandle MeshDetailsDelegateHandle;
};

#undef LOCTEXT_NAMESPACE

IMPLEMENT_MODULE(FEntitySkeletalAnimationEditorModule, EntitySkeletalAnimationEditor);
