// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Styling/SlateTypes.h"
#include "UObject/Object.h"
#include "Text3DFormatStyleBase.generated.h"

class UFont;
struct FTextBlockStyle;
struct FTypefaceEntry;

/** Text3D rich text format styles */
UCLASS(MinimalAPI, EditInlineNew, ClassGroup=Text3D, DisplayName="FormatStyle", AutoExpandCategories=(Style))
class UText3DFormatStyleBase : public UObject
{
	GENERATED_BODY()

public:
	UText3DFormatStyleBase();

	const FTextBlockStyle& GetTextStyle() const;

	UFUNCTION(BlueprintCallable, Category = "Text3D|Style")
	TEXT3D_API void SetStyleName(FName InName);

	UFUNCTION(BlueprintPure, Category = "Text3D|Style")
	FName GetStyleName() const
	{
		return StyleName;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Style")
	TEXT3D_API void SetFont(UFont* InFont);

	UFUNCTION(BlueprintPure, Category = "Text3D|Style")
	UFont* GetFont() const
	{
		return Font;
	}

	UFUNCTION(BlueprintCallable, Category = "Text3D|Style")
	TEXT3D_API void SetFontTypeface(FName InTypeface);

	UFUNCTION(BlueprintPure, Category = "Text3D|Style")
	FName GetFontTypeface() const
	{
		return FontTypeface;
	}

protected:
	//~ Begin UObject
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent) override;
#endif
	//~ End UObject

	void OnStylePropertiesChanged();
	void UpdateTextStyle();
	void OnFontChanged();

	UFUNCTION()
	TArray<FName> GetTypefaceNames() const;
	TArrayView<const FTypefaceEntry> GetAvailableTypefaces() const;

	/** Style name used in text */
	UPROPERTY(EditAnywhere, Setter, Getter, Category="Style", meta=(AllowPrivateAccess="true"))
	FName StyleName = NAME_None;

	/** Text font defines the style of rendered characters */
	UPROPERTY(EditAnywhere, Setter, Getter, Category="Style", meta=(AdvancedFontPicker, AllowPrivateAccess="true"))
	TObjectPtr<UFont> Font;

	/** Text font face, subset within font like bold, italic, regular */
	UPROPERTY(EditAnywhere, Setter, Getter, Category="Style", meta=(GetOptions="GetTypefaceNames", AllowPrivateAccess="true"))
	FName FontTypeface;

	FTextBlockStyle TextStyle;
};
