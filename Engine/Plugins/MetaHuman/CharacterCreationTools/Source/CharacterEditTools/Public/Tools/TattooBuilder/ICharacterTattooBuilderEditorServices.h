// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/NotNull.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

#define UE_API CHARACTEREDITTOOLS_API

class UCharacterTattooBuilderConfig;
struct FCharacterTattooBuilderMaterialBinding;
class UMaterialInstanceConstant;
class UObject;
class UTexture;
class UTexture2D;
class UTextureRenderTarget2D;

#if WITH_EDITOR

/**
 * Editor-only Tattoo Builder services (texture saves, surface data builds) that the runtime tool, library and config
 * call without depending on the editor module. Implemented by CharacterEditToolsEditor; null without it (the runtime fallback).
 */
class ICharacterTattooBuilderEditorServices
{
public:
	virtual ~ICharacterTattooBuilderEditorServices() = default;

	/** The services of the loaded CharacterEditToolsEditor module (ICharacterEditToolsEditorModule::GetTattooBuilderServices), else null. */
	UE_API static const ICharacterTattooBuilderEditorServices* Get();

	// ---------------- Assembly outputs ----------------

	/** What SaveOutputTextures saves: a surface's colour map as its two Assembly textures. */
	struct FOutputSaveRequest
	{
		/** The surface's colour map (rgb = linear colour, a = coverage; any output format). */
		UTextureRenderTarget2D* Color = nullptr;

		/** Outer of the new textures; null = the transient package. */
		UObject* Outer = nullptr;

		/** Name of the colour texture. */
		FName ColorName;

		/** Name of the alpha (coverage) texture. */
		FName AlphaName;

		/** Stores the colour texture as BC7 instead of BC3 (Quality.bHighQualityAssemblyCompression). */
		bool bHighQualityCompression = false;

		/** Texels the colour is dilated into zero coverage (Quality.AssemblyDilateRings, 0..64), so mips don't pull in black. */
		int32 DilateRings = 0;
	};

	/** The textures SaveOutputTextures made. */
	struct FSavedOutputTextures
	{
		/** BGRA8 sRGB colour, rgb dilated. */
		UTexture2D* Color = nullptr;

		/** Linear G8 coverage. */
		UTexture2D* Alpha = nullptr;
	};

	/** The maps ApplyOutputsToMaterial writes into a material. */
	struct FMaterialOutputs
	{
		/** The surface's colour texture; required with content. */
		UTexture* Color = nullptr;

		/** The surface's alpha texture; required with content. */
		UTexture* Alpha = nullptr;

		/** True: the maps, constant textures and active scalars are bound; false: the binding's inactive state (clear texture, inactive scalars). */
		bool bHasContent = false;
	};

	/**
	 * Both Assembly textures of a surface from its colour map with one GPU-encoded readback of 4 B/texel: colour = BGRA8 sRGB, its rgb
	 * dilated into zero coverage first (covered texels and coverage unchanged), alpha = G8 from a. Without a renderer: a CPU readback,
	 * no dilation. False + OutError when either texture could not be made.
	 */
	virtual bool SaveOutputTextures(const FOutputSaveRequest& InRequest, FSavedOutputTextures& OutTextures,
		FText& OutError) const = 0;

	/** Writes a surface's maps (or the inactive binding) into an assembled material instance constant, through InBinding (the appearance's tattoo builder mapping). */
	virtual bool ApplyOutputsToMaterial(UMaterialInstanceConstant* InMaterial, const FCharacterTattooBuilderMaterialBinding& InBinding,
		const FMaterialOutputs& InOutputs, FText& OutError) const = 0;

	// ---------------- Surface data ----------------

	/** See UCharacterTattooBuilderConfig::UpdateSurfaceData. */
	virtual bool UpdateSurfaceData(TNotNull<UCharacterTattooBuilderConfig*> InConfig, bool bInForce, FText& OutError) const = 0;
};

#endif

#undef UE_API
