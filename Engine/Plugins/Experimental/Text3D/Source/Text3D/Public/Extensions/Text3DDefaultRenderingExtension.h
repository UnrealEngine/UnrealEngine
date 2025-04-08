// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Text3DRenderingExtensionBase.h"
#include "Text3DTypes.h"
#include "Text3DDefaultRenderingExtension.generated.h"

/** Extension that handles rendering data for Text3D */
UCLASS(MinimalAPI)
class UText3DDefaultRenderingExtension : public UText3DRenderingExtensionBase
{
	GENERATED_BODY()

public:
	/** Get the value of CastShadow. */
	UFUNCTION(BlueprintPure, Category = "Text3D|Rendering")
	bool GetCastShadow() const
	{
		return bCastShadow;
	}

	/** Set the value of CastShadow. */
	UFUNCTION(BlueprintCallable, Category = "Text3D|Rendering")
	void SetCastShadow(bool bInCastShadow);
	
	/** Get the value of CastHiddenShadow. */
	UFUNCTION(BlueprintPure, Category = "Text3D|Rendering")
	bool GetCastHiddenShadow() const
	{
		return bCastHiddenShadow;
	}

	/** Set the value of CastHiddenShadow. */
	UFUNCTION(BlueprintCallable, Category = "Text3D|Rendering")
	void SetCastHiddenShadow(bool bInCastShadow);
	
protected:
	//~ Begin UObject
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& InEvent) override;
#endif
	//~ End UObject

	//~ Begin UText3DRenderingExtensionBase
	virtual bool GetTextCastShadow() const override;
	virtual void SetTextCastShadow(bool bInValue) override;
	virtual bool GetTextCastHiddenShadow() const override;
	virtual void SetTextCastHiddenShadow(bool bInValue) override;
	//~ End UText3DRenderingExtensionBase

	void OnRenderingOptionsChanged();

	/** Controls whether the text glyphs should cast a shadow or not. */
	UPROPERTY(EditAnywhere, Getter = "GetCastShadow", Setter = "SetCastShadow", Category = "Rendering", meta = (AllowPrivateAccess = "true"))
	bool bCastShadow = true;

	/** Controls whether the text glyphs should cast a shadow or not. */
	UPROPERTY(EditAnywhere, Getter = "GetCastShadow", Setter = "SetCastShadow", Category = "Rendering", meta = (AllowPrivateAccess = "true"))
	bool bCastHiddenShadow = false;
};
