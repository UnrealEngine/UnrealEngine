// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderSettingsVolumeComponentCustomization.h"
#include "RenderSettings/RenderSettingsVolumeComponent.h"
#include "Entity.h"
#include "MeshEntityComponent.h"
#include "VerseVM/VVMNames.h"
#include "Components/AssetComponentHelpers.h"
#include "LevelEditor.h"
#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "IPropertyUtilities.h"
#include "Editor/UnrealEdEngine.h"
#include "PropertyHandle.h"
#include "SceneGraphEditorUtil.h"
#include "UnrealEdGlobals.h"

#define LOCTEXT_NAMESPACE "FRenderSettingsVolumeComponentCustomization"

void FRenderSettingsVolumeComponentCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayoutBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailLayoutBuilder.GetObjectsBeingCustomized(Objects);

	for (const TWeakObjectPtr<UObject>& WeakObjectPtr : Objects)
	{
		UObject* Object = WeakObjectPtr.Get();

		if (verse::render_settings_volume_component* Component = Cast<verse::render_settings_volume_component>(Object))
		{
			verse::entity& Entity = *Component->Entity.Get().Get();

			bool bHasValidTarget = Entity.HasComponentOfType<verse::mesh_component>();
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
									.Text(LOCTEXT("RenderSettingsVolumeComponent_NoBounds", "This volume is unbounded. Add a mesh_component to limit its effects to within the mesh bounds."))
									.Font(DetailLayoutBuilder.GetDetailFont())
									.AutoWrapText(true)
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