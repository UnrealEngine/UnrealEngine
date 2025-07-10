// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/CustomizableObjectEditorSettings.h"

#include "MuCO/CustomizableObjectSystemPrivate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CustomizableObjectEditorSettings)

UCustomizableObjectEditorSettings::UCustomizableObjectEditorSettings()
	: EditorDerivedDataCachePolicy(ECustomizableObjectDDCPolicy::Default)
	, CookDerivedDataCachePolicy(ECustomizableObjectDDCPolicy::Default)
{

}
