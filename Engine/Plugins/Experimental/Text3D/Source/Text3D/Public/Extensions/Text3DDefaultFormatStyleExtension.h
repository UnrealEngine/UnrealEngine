// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Text3DFormatStyleExtensionBase.h"
#include "Text3DDefaultFormatStyleExtension.generated.h"

class FSlateStyleSet;
class UText3DFormatStyleBase;
struct FTextBlockStyle;

UCLASS(MinimalAPI)
class UText3DDefaultFormatStyleExtension : public UText3DFormatStyleExtensionBase
{
	GENERATED_BODY()
	
protected:
	//~ Begin UObject
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif
	//~ End UObject

	//~ Begin UText3DFormatStyleExtensionBase
	virtual TSharedPtr<FTextBlockStyle> GetDefaultStyle() const override;
    virtual TSharedPtr<FSlateStyleSet> GetCustomStyles() const override;
    //~ End UText3DFormatStyleExtensionBase
    
    //~ Begin UText3DExtensionBase
    virtual EText3DExtensionResult PreRendererUpdate(const UE::Text3D::Renderer::FUpdateParameters& InParameters) override;
    virtual EText3DExtensionResult PostRendererUpdate(const UE::Text3D::Renderer::FUpdateParameters& InParameters) override;
    //~ End UText3DExtensionBase

	/**
	 * Define your styles and use them in text like this <MyStyle>...</>,
	 * the text between start and end tag will have this style applied
	 */
	UPROPERTY(EditInstanceOnly, Instanced, Category="Style", NoClear, meta=(AllowPrivateAccess="true"))
	TSet<TObjectPtr<UText3DFormatStyleBase>> FormatStyles;

private:
	TSharedPtr<FTextBlockStyle> DefaultFontStyle;
    TSharedPtr<FSlateStyleSet> TextStyleSet;
};
