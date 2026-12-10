// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "Styling/SlateWidgetStyle.h"
#include "Styling/SlateWidgetStyleContainerBase.h"
#include "SlateWidgetStyleAsset.generated.h"

class Error;
class USlateWidgetStyleContainerBase;

/**
 * Just a wrapper for the struct with real data in it.
 */
UCLASS(MinimalApi, hidecategories=Object)
class USlateWidgetStyleAsset : public UObject
{
	GENERATED_BODY()
		  
public:  
	/**  */
	UPROPERTY(Category=Appearance, EditAnywhere, Instanced)
	TObjectPtr<USlateWidgetStyleContainerBase> CustomStyle;

	template< class WidgetStyleType >            
	const WidgetStyleType* GetStyle() const 
	{
		return static_cast< const WidgetStyleType* >( GetStyle( WidgetStyleType::TypeName ) );
	}

	template< class WidgetStyleType >            
	const WidgetStyleType* GetStyleChecked() const 
	{
		return static_cast< const WidgetStyleType* >( GetStyleChecked( WidgetStyleType::TypeName ) );
	}

	SLATECORE_API const FSlateWidgetStyle* GetStyle( const FName DesiredTypeName ) const;

	SLATECORE_API const FSlateWidgetStyle* GetStyleChecked( const FName DesiredTypeName ) const;
};
