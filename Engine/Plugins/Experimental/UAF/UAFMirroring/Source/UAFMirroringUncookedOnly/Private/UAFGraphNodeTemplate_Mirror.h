// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimGraphUncookedOnlyUtils.h"
#include "AnimNextController.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateIconFinder.h"
#include "Templates/UAFGraphNodeTemplate.h"
#include "MirroringTraitData.h"
#include "Animation/MirrorDataTable.h"

#include "UAFGraphNodeTemplate_Mirror.generated.h"

#define LOCTEXT_NAMESPACE "UAFGraphNodeTemplate_Mirror"

UCLASS()
class UUAFGraphNodeTemplate_Mirror : public UUAFGraphNodeTemplate
{
	GENERATED_BODY()

	UUAFGraphNodeTemplate_Mirror()
	{
		Title = LOCTEXT("MirrorTitle", "Mirror");
		TooltipText = LOCTEXT("MirrorTooltip", "Mirror an input using a mirror data table");
		Category = LOCTEXT("MirrorCategory", "UAF");
		MenuDescription = LOCTEXT("MirrorMenuDesc", "Mirror");
		Color = FLinearColor(FColor(62, 140, 35)); // From UAssetDefinition_DataTable
		Icon = *FSlateIconFinder::FindIconForClass(UMirrorDataTable::StaticClass()).GetIcon();
		Traits =
		{
			TInstancedStruct<UE::UAF::FMirroringTraitData>::Make(),
		};
		DragDropAssetTypes.Add(UMirrorDataTable::StaticClass());
		SetCategoryForPinsInLayout(
			{
				GET_PIN_PATH_STRING_CHECKED(FMirroringTraitSharedData, Input),
				GET_PIN_PATH_STRING_CHECKED(FMirroringTraitSharedData, Settings),
			},
			FRigVMPinCategory::GetDefaultCategoryName(),
			NodeLayout,
			true);
	}
};

#undef LOCTEXT_NAMESPACE