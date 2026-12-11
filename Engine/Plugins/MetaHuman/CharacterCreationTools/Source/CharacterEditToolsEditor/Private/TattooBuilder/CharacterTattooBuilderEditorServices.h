// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/NotNull.h"
#include "Tools/TattooBuilder/ICharacterTattooBuilderEditorServices.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

class UCharacterTattooBuilderConfig;
struct FCharacterTattooBuilderMaterialBinding;
class UMaterialInstanceConstant;
class UObject;
class UTexture;
class UTexture2D;
class UTextureRenderTarget2D;

/**
 * ICharacterTattooBuilderEditorServices of this module (owned by FCharacterEditToolsEditorModule); the contracts are documented on the interface.
 * Output part: CharacterTattooBuilderOutputServices.cpp.
 * Surface data part: SurfaceData/CharacterTattooBuilderConfigSurfaceData.cpp.
 */
class FCharacterTattooBuilderEditorServices final : public ICharacterTattooBuilderEditorServices
{
public:
	//~Begin ICharacterTattooBuilderEditorServices interface
	virtual bool SaveOutputTextures(const FOutputSaveRequest& InRequest, FSavedOutputTextures& OutTextures, FText& OutError) const override;
	virtual bool ApplyOutputsToMaterial(UMaterialInstanceConstant* InMaterial, const FCharacterTattooBuilderMaterialBinding& InBinding,
		const FMaterialOutputs& InOutputs, FText& OutError) const override;
	virtual bool UpdateSurfaceData(TNotNull<UCharacterTattooBuilderConfig*> InConfig, bool bInForce, FText& OutError) const override;
	//~End ICharacterTattooBuilderEditorServices interface

	/** What SaveOutputTexture saves: one render target as one texture. */
	struct FOutputTextureSaveRequest
	{
		/** The render target to save. */
		UTextureRenderTarget2D* Source = nullptr;

		/** Outer of the new texture; null = the transient package. */
		UObject* Outer = nullptr;

		/** Name of the new texture. */
		FName Name;

		/** True: sRGB BGRA8 colour (RGB = colour, A = coverage); false: linear G8 alpha from the coverage (R). */
		bool bSRGB = true;

		/** The colour map is BC7 instead of BC3 (Quality.bHighQualityAssemblyCompression), set before its only compile. */
		bool bHighQualityCompression = false;
	};

	/** One map at a time, read back on the CPU in its own format (the tests; the Assembly uses SaveOutputTextures). */
	static UTexture2D* SaveOutputTexture(const FOutputTextureSaveRequest& InRequest, FText& OutError);
};
