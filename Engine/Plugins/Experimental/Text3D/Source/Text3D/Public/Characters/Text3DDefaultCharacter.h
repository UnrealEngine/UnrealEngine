// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DCharacterBase.h"
#include "Text3DTypes.h"
#include "Text3DDefaultCharacter.generated.h"

/** Holds data for a single character in Text3D */
UCLASS(MinimalAPI, AutoExpandCategories=(Character))
class UText3DDefaultCharacter : public UText3DCharacterBase
{
	GENERATED_BODY()

public:
	static TEXT3D_API FName GetKerningPropertyName();

	TEXT3D_API void SetKerningOverride(bool bInKerningOverride);
	bool GetKerningOverride() const
	{
		return bKerningOverride;
	}

	TEXT3D_API void SetKerning(float InKerning);
	float GetKerning() const
	{
		return Kerning;
	}

protected:
	//~ Begin UObject
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InEvent) override;
#endif
	//~ End UObject

	//~ Begin UText3DCharacterBase
	virtual TOptional<float> GetCharacterKerning() const override;
	//~ End UText3DCharacterBase

	UPROPERTY(EditInstanceOnly, Getter="GetKerningOverride", Setter="SetKerningOverride", Category="Character", meta=(InlineEditConditionToggle, AllowPrivateAccess = "true"))
	bool bKerningOverride = false;

	/** Kerning adjusts the space between this character */
	UPROPERTY(EditInstanceOnly, Getter, Setter, Category="Character", meta=(EditCondition="bKerningOverride", AllowPrivateAccess = "true"))
	float Kerning;
};
