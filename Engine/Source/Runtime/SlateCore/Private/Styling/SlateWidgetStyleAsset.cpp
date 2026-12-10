// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Styling/SlateWidgetStyleAsset.h"

#include "Styling/SlateWidgetStyleContainerBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SlateWidgetStyleAsset)

const FSlateWidgetStyle* USlateWidgetStyleAsset::GetStyle( const FName DesiredTypeName ) const
{
	if ( CustomStyle == nullptr )
	{
		return nullptr;
	}

	const FSlateWidgetStyle* Style = CustomStyle->GetStyle();

	if ( (Style == nullptr) || (Style->GetTypeName() != DesiredTypeName) )
	{
		return nullptr;
	}

	return Style;
}

const FSlateWidgetStyle* USlateWidgetStyleAsset::GetStyleChecked( const FName DesiredTypeName ) const
{
	if ( CustomStyle == nullptr )
	{
		UE_LOGF( LogSlateStyle, Error, "USlateWidgetStyleAsset::GetStyle : No custom style set for '%ls'.", *GetPathName() );
		return nullptr;
	}

	const FSlateWidgetStyle* Style = CustomStyle->GetStyle();

	if ( Style == nullptr )
	{
		UE_LOGF( LogSlateStyle, Error, "USlateWidgetStyleAsset::GetStyle : No style found in custom style set for '%ls'.", *GetPathName() );
		return nullptr;
	}

	if ( Style->GetTypeName() != DesiredTypeName )
	{
		UE_LOGF( LogSlateStyle, Error, "USlateWidgetStyleAsset::GetStyle : The custom style is not of the desired type. Desired: '%ls', Actual: '%ls'", *DesiredTypeName.ToString(), *Style->GetTypeName().ToString() );
		return nullptr;
	}

	return Style;
}
