// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PostFxComponentCustomization.h"
#include "RenderSettings/PostFxSettingsComponent.h"
#include "RenderSettings/RenderSettingsVolumeComponent.h"
#include "Entity.h"
#include "VerseVM/VVMNames.h"
#include "MeshEntityComponent.h"
#include "LevelEditor.h"
#include "Components/AssetComponentHelpers.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "IPropertyUtilities.h"
#include "Editor/UnrealEdEngine.h"
#include "PropertyHandle.h"
#include "SceneGraphEditorUtil.h"
#include "UnrealEdGlobals.h"

#define LOCTEXT_NAMESPACE "FPostFxComponentCustomization"

static bool IsInstanceOfAnyClassByName(const UObject* Object, const TSet<FName>& NameClasses)
{
    if (!Object) return false;

    UClass* Current = Object->GetClass();
    while (Current)
    {
        if (NameClasses.Contains(Current->GetFName()))
        {
            return true;
        }
        Current = Current->GetSuperClass();
    }
    return false;
}

// Return true if the entity has a component that is a valid target for post_fx_settings_component
static bool TryFindValidTargetComponent(verse::entity& Entity)
{
	TArray<TNonNullPtr<verse::component>> Components;
	Entity.GetComponents(Components);
	TNonNullPtr<verse::component>* Result = Components.FindByPredicate([](const TNonNullPtr<verse::component>& ComponentPtr)
		{
			// Somewhat hacky to have hardcoded names, but VerseCamera is not in this module
			const TSet<FName> ComponentNames
			{
				FName("perspective_camera_component"),
				FName("orthographic_camera_component"),
				FName("physical_camera_component")
			};

			if (IsInstanceOfAnyClassByName(ComponentPtr.Get(), ComponentNames))
			{
				return true;
			}
			return false;
		});
	return Result != nullptr || Entity.HasComponentOfType<verse::render_settings_volume_component>();
}

static void SpawnComponentOfType(const TArray<TWeakObjectPtr<UObject>>& SiblingComponents, const TSubclassOf<verse::component>& ComponentType)
{
	for (const TWeakObjectPtr<UObject>& WeakObjectPtr : SiblingComponents)
	{
		UObject* Object = WeakObjectPtr.Get();

		if (verse::component* Component = Cast<verse::component>(Object))
		{
			UE::SceneGraphAPI::CreateComponent(Component->Entity.Get(), ComponentType);
			Component->Entity.Get()->PostEditChange();
			GEditor->NoteSelectionChange();
		}
	}
	
	FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
	LevelEditor.BroadcastComponentsEdited();
	LevelEditor.BroadcastRedrawViewports(false);
}

template<typename TComponentType>
static void SpawnComponentOfType(const TArray<TWeakObjectPtr<UObject>>& SiblingComponents)
{
	SpawnComponentOfType(SiblingComponents, TComponentType::StaticClass());
}


void FPostFxComponentCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayoutBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailLayoutBuilder.GetObjectsBeingCustomized(Objects);
	
	for (const TWeakObjectPtr<UObject>& WeakObjectPtr : Objects)
	{
		UObject* Object = WeakObjectPtr.Get();

		if (verse::post_fx_settings_component* Component = Cast<verse::post_fx_settings_component>(Object))
		{
			verse::entity& Entity = *Component->Entity.Get().Get();

			bool bHasValidTarget = TryFindValidTargetComponent(Entity);
			verse::render_settings_volume_component* Volume = Entity.GetComponentByType<verse::render_settings_volume_component>();
			if (!bHasValidTarget)
			{
				IDetailCategoryBuilder& Builder = DetailLayoutBuilder.EditCategoryAllowNone(NAME_None);
				Builder.SetSortOrder(-1000);
				Builder.AddCustomRow(FText::GetEmpty())
				.WholeRowContent()
				[
					SNew(SBorder)
					.Padding(0)
					.BorderImage(FAppStyle::GetBrush("NoBorder"))
					[
						SNew(SBox)
						[
							SNew(SBorder)
							.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
							[
								SNew(SHorizontalBox)

								+ SHorizontalBox::Slot()
								.FillWidth(1.f)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
									.Text(LOCTEXT("PostFXComponent_NoTarget", "This component requires a target, such as a render_settings_volume_component or a camera."))
									.Font(DetailLayoutBuilder.GetDetailFont())
									.AutoWrapText(true)
								]

								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(8, 0, 8, 0)
								[
									SNew(SButton)
									.ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>("Button"))
									.OnClicked_Lambda([Objects]() -> FReply
										{
											SpawnComponentOfType<verse::render_settings_volume_component>(Objects);

											return FReply::Handled();
										})
									[
										SNew(STextBlock)
										.Text(LOCTEXT("PostFXComponent_AddVolume", "Add volume component"))
									]
								]
							]
						]
					]
				];
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE