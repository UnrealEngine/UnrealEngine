// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once


#include "Engine/TextureRenderTarget2D.h" // ETextureRenderTargetFormat
#include "LandscapePatchUtil.h" // FLandscapeHeightPatchConvertToNativeParams

#include "LandscapeTextureBackedRenderTarget.generated.h"

class UTexture2D;
class UTextureRenderTarget2D;

/**
 * A combination of a render target and UTexture2D that allows render target to be saved across save/load/etc
 * by copying the data back and forth from the internal texture.
 */
UCLASS(Abstract)
class ULandscapeTextureBackedRenderTargetBase : public UObject
{
	GENERATED_BODY()

public:

	virtual UTextureRenderTarget2D* GetRenderTarget() { return RenderTarget; }
	virtual UTexture2D* GetInternalTexture() { return InternalTexture; }

	UE_DEPRECATED(5.9, "Internal Texture Only mode is deprecated. Use a UTexture2D instead")
	virtual void SetUseInternalTextureOnly(bool bUseInternalTextureOnlyIn, bool bCopyExisting = true);

	virtual void SetResolution(int32 SizeXIn, int32 SizeYIn);


	/**
	 * Initializes the render target and the internal backing texture
	 * @param InClearColor color that the render target will be cleared to
	 */
	virtual void Initialize(const FLinearColor& InClearColor = FLinearColor::Black);

	virtual bool CopyToInternalTexture();
	virtual bool CopyBackFromInternalTexture();

#if WITH_EDITOR
	// UObject
	virtual void PreSave(FObjectPreSaveContext SaveContext) override;
	virtual void PostLoad() override;
	virtual void PreDuplicate(FObjectDuplicationParameters& DupParams) override;
	virtual void ExportCustomProperties(FOutputDevice& Out, uint32 Indent) override;
	virtual void PostEditImport() override;
	virtual void PostEditUndo() override;
#endif // WITH_EDITOR

	// This is a very bespoke function to work around UE-225445, see comment in cpp file
	UE_INTERNAL void SetTemporarilyNonTransactional(bool bInIsTemporarilyNonTransactional);

protected:
	// Allows us to disable copying back and forth between render target and texture when this is not possible
	// (for instance, when rendering is turned off, so render target resources are not allocated).
	virtual bool IsCopyingBackAndForthAllowed();

	virtual ETextureSourceFormat GetInternalTextureFormat() PURE_VIRTUAL(ULandscapeTextureBackedRenderTargetBase::GetInternalTextureFormat, return ETextureSourceFormat::TSF_G8;);
	virtual ETextureRenderTargetFormat GetRenderTargetFormat() PURE_VIRTUAL(ULandscapeTextureBackedRenderTargetBase::GetRenderTargetFormat, return ETextureRenderTargetFormat::RTF_R8;);

	FString GetPrettyOwnerNameForDebug() const;
	void ReinitializeRenderTarget(bool bClear, const FLinearColor& InClearColor = FLinearColor::Black);

#if WITH_EDITOR
	bool ValidateRenderTargetFormat();
	UTexture2D* CreateInternalTexture();
	virtual void OnInternalTextureReinitialized() {}
#endif // WITH_EDITOR

public:
	UPROPERTY(VisibleAnywhere, Category = DebugData)
	TObjectPtr<UTexture2D> InternalTexture = nullptr;

	UPROPERTY(VisibleAnywhere, Category = DebugData, Transient, DuplicateTransient)
	TObjectPtr<UTextureRenderTarget2D> RenderTarget = nullptr;

	UPROPERTY(VisibleAnywhere, Category = DebugData)
	int32 SizeX = 32;

	UPROPERTY(VisibleAnywhere, Category = DebugData)
	int32 SizeY = 32;

	UE_DEPRECATED(5.9, "Internal Texture Only mode has been deprecated, it was synonimous with certain unneeded assumptions wrt heightmaps that led to precision issues. Use a UTexture2D instead")
	UPROPERTY()
	bool bUseInternalTextureOnly = false;

protected:
	UPROPERTY()
	// Allows to indicate that the object has temporarily lost its RF_Transactional flag and should not add it back, neither to itself or to 
	//  any of its sub-objects at this time (see SetTemporarilyNonTransactional)
	bool bIsTemporarilyNonTransactional = false;
};

UCLASS()
class ULandscapeWeightTextureBackedRenderTarget : public ULandscapeTextureBackedRenderTargetBase
{
	GENERATED_BODY()

public:
	virtual void SetUseAlphaChannel(bool bUseAlphaChannelIn);

protected:
	virtual ETextureSourceFormat GetInternalTextureFormat() override;
	virtual ETextureRenderTargetFormat GetRenderTargetFormat() override;

	UPROPERTY()
	bool bUseAlphaChannel = true;
};

UCLASS()
class ULandscapeHeightTextureBackedRenderTarget : public ULandscapeTextureBackedRenderTargetBase
{
	GENERATED_BODY()

public:
	//~ Begin UObject Interface
	virtual void PostLoad() override;
	//~ End UObject Interface

	virtual void SetFormat(ETextureRenderTargetFormat FormatToUse);
	virtual bool CopyToInternalTexture() override;
	virtual bool CopyBackFromInternalTexture() override;

	void SetWasBuiltFromLandscapeNativeFormat(bool bInWasBuiltFromLandscapeNativeFormat);
	bool WasBuiltFromLandscapeNativeFormat() const
	{ 
		return bWasBuiltFromLandscapeNativeFormat;
	}

	UE_DEPRECATED(5.9, "ConversionParams was only ever useful for converting from landscape native height format back and forth to other formats, but now that all RT types can be converted losslessly, this is not neede anymore, except for the (one-time) data conversion from the old format to the new")
	UPROPERTY()
	FLandscapeHeightPatchConvertToNativeParams ConversionParams_DEPRECATED;

protected:
	virtual ETextureSourceFormat GetInternalTextureFormat() override;
	virtual ETextureRenderTargetFormat GetRenderTargetFormat() override { return RenderTargetFormat; }

#if WITH_EDITOR
	virtual void OnInternalTextureReinitialized() override;
#endif // WITH_EDITOR

	UPROPERTY()
	TEnumAsByte<ETextureRenderTargetFormat> RenderTargetFormat = ETextureRenderTargetFormat::RTF_R32f;

	// For deprecation purposes : if we load from a previous format, height textures were stored in the landscape native format (custom 16 bits format 
	//  on RG channels for height) and we therefore have to perform a one-time conversion when copying back from internal texture
	//  The property is an unset TOptional that gets set on PostLoad, such that : 
	//  - For a new ULandscapeHeightTextureBackedRenderTarget, it's unset until CopyToInternalTexture() is called 
	//  - For an existing ULandscapeHeightTextureBackedRenderTarget that gets loaded but has not been converted to the new format, it's unset until PostLoad(), then gets set to true
	//  - For an existing ULandscapeHeightTextureBackedRenderTarget that gets loaded but has been converted already, it already has a false value in PostLoad (and forever), 
	//  because CopyToInternalTexture() must have been called before serializing
	//  Note: the same could have been achieved with a serialization version bump
	UPROPERTY()
	TOptional<bool> TextureRequiresConversionFromLandscapeNativeFormatOptional;

	// Indicates the render target was built from a backing texture that was still using legacy landscape native format : these being subject to precision issues, the only
	//  solution is for the user to trigger a new render of the render target, so this property allows to track this
	UPROPERTY()
	bool bWasBuiltFromLandscapeNativeFormat = false;
};
