// Copyright Epic Games, Inc. All Rights Reserved.

#include "MuCOE/Nodes/CONodeExternalTypeParameter.h"

#include "MuCOE/EdGraphSchema_CustomizableObject.h"

#define LOCTEXT_NAMESPACE "CustomizableObjectEditor"


FText UCONodeExternalTypeParameter::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	const FText Title = Super::GetNodeTitle(TitleType);
	
	if (TitleType == ENodeTitleType::ListView)
	{
		return Title;
	}
	else
	{
		return FText::Format(LOCTEXT("ExternalParameter_NodeTitle", "{0}\nExternal"), Title);
	}
}


FName UCONodeExternalTypeParameter::GetCategory() const
{
	if (DefaultValue.IsValid())
	{
		CachedType = UEdGraphSchema_CustomizableObject::GetPinCategoryName(DefaultValue.GetScriptStruct());
	}
	
	return CachedType;
}


FText UCONodeExternalTypeParameter::GetCategoryFriendlyName() const
{
	if (DefaultValue.IsValid())
	{
		CachedFriendlyName = UEdGraphSchema_CustomizableObject::GetPinCategoryFriendlyName(DefaultValue.GetScriptStruct());
	}

	return CachedFriendlyName;
}


bool UCONodeExternalTypeParameter::IsLoaded() const
{
	return DefaultValue.IsValid();
}


#undef LOCTEXT_NAMESPACE

