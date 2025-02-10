// Copyright Epic Games, Inc. All Rights Reserved.

#include "Components/MaterialStageBlends/DMMSBAdd.h"

#define LOCTEXT_NAMESPACE "DMMaterialStageBlendAdd"

UDMMaterialStageBlendAdd::UDMMaterialStageBlendAdd()
	: UDMMaterialStageBlendFunction(
		LOCTEXT("BlendAdd", "Add"),
		LOCTEXT("BlendAddDescription", "Add increases the brightness of the base layer based on the blend layer on a per channel basis."),
		"DM_Blend_Add", 
		TEXT("/Script/Engine.MaterialFunction'/DynamicMaterial/MaterialFunctions/Blends/MF_DM_Blend_Add.MF_DM_Blend_Add'")
	)
{
}

#undef LOCTEXT_NAMESPACE
