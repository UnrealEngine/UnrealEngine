// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "ImageCore.h"
#include "Misc/Optional.h"
#include "StructUtils/InstancedStruct.h"
#include "StructUtils/StructView.h"
#include "Templates/Tuple.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"
#include "CharacterTextureSynthesisState.generated.h"

#define UE_API CHARACTEREDITSTATE_API

/** Where a stored texture came from, so a change that regenerates the synthesized maps can drop the others. */
UENUM()
enum class ECharacterTextureOrigin : uint8
{
	/** Generated from the character's inputs by texture synthesis. */
	Synthesized,
	/** Authored or captured at a higher resolution elsewhere; wins over a synthesized texture of the same output. */
	HighResolution,
};

/** Size and pixel format of a stored texture, as it was before compression. */
USTRUCT()
struct FCharacterTextureInfo
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	int32 SizeX = 0;

	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	int32 SizeY = 0;

	/** An ERawImageFormat::Type, stored as its value because the enum is not reflected. */
	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	uint8 Format = 0;

	/** An EGammaSpace, stored as its value because the enum is not reflected. PNG keeps no gamma of its own. */
	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	uint8 GammaSpace = 0;

	bool operator==(const FCharacterTextureInfo& InOther) const = default;
};

/** One stored texture: what it is, where it came from, and its pixels. */
USTRUCT()
struct FCharacterTextureEntry
{
	GENERATED_BODY()

	/**
	 * The TS config asset (UTextureSynthesisConfig) of the model that made the texture. Two models may both make an
	 * output of the same name, so an entry is found by its model and output.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	FSoftObjectPath Model;

	/** The model output the texture is, by the name of its entry in the model's outputs enum (such as "Albedo"). */
	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	FName Output;

	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	ECharacterTextureOrigin Origin = ECharacterTextureOrigin::Synthesized;

	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	FCharacterTextureInfo Info;

	/** The pixels as PNG, so the texture survives save and load without loss. Not visible: it is megabytes of bytes. */
	UPROPERTY()
	TArray<uint8> PngData;

	/**
	 * What the texture was made from (inputs, head mesh, model version, settings), as the tool that stored it hashes
	 * them. A key that no longer matches means the texture is stale and is regenerated once the model is ready.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	FString SourceKey;

	/**
	 * The version of the model that made the texture (UE::TextureSynthesis::FTextureSynthesisSession::GetModelVersion), so that a
	 * reader without a session, such as the assembly, can tell a texture of another model. Empty when unknown, such as for
	 * textures that no model made.
	 */
	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	FString ModelVersion;

	/**
	 * The inputs the texture was made from, a value of the model's inputs struct, so that the parameters written with the
	 * texture (the mapping's parameter bindings) can match it while it is stale. Empty when unknown, such as for textures
	 * stored before it was recorded or that no model made.
	 */
	UPROPERTY()
	FInstancedStruct SourceInputs;

	/** What identifies an entry within a state: there is at most one per model, output and origin. */
	UE_API TTuple<FSoftObjectPath, FName, ECharacterTextureOrigin> GetKey() const;

	/** Decodes the pixels, in the stored format and gamma. Unset when there are none or they are corrupt. Game thread only (it may load the ImageWrapper module). */
	UE_API TOptional<FImage> DecodeImage() const;
};

/**
 * The textures a character stores so that it opens with them at once, before (or without) the texture synthesis
 * that makes them. A cache: the inputs stay the source of truth, and every texture can be made again from them. Stored on
 * the host asset like the other tool states; editor-only data there, because cooked characters use baked materials.
 */
USTRUCT()
struct FCharacterTextureSynthesisState
{
	GENERATED_BODY()

	/** At most one entry per model, output and origin. */
	UPROPERTY(VisibleAnywhere, Category = "Texture Synthesis")
	TArray<FCharacterTextureEntry> Textures;

	/** The entry of InOutput of the model InModel from InOrigin, or null. */
	UE_API const FCharacterTextureEntry* Find(const FSoftObjectPath& InModel, FName InOutput, ECharacterTextureOrigin InOrigin) const;

	/** The entry to show for InOutput of the model InModel: a high-resolution one when present, else the synthesized one, else null. */
	UE_API const FCharacterTextureEntry* FindBest(const FSoftObjectPath& InModel, FName InOutput) const;

	/**
	 * Compresses InImage to PNG and stores it as the entry of InOutput of the model InModel from InOrigin, replacing any
	 * earlier one. Formats PNG cannot hold (float) are converted first, so only 8 and 16 bit images round-trip exactly.
	 * False, leaving the state unchanged, when the model or the output is none, the image is empty or it cannot be
	 * compressed. InModelVersion is the version of the model that made the image, empty when unknown; InSourceInputs the
	 * inputs it was made from, empty when unknown. Game thread only (it may load the ImageWrapper module).
	 */
	UE_API bool Store(
		const FSoftObjectPath& InModel,
		FName InOutput,
		ECharacterTextureOrigin InOrigin,
		FImageView InImage,
		FStringView InSourceKey,
		FStringView InModelVersion = {},
		FConstStructView InSourceInputs = {});

	/** Removes the entry of InOutput of the model InModel from InOrigin. Returns whether there was one. */
	UE_API bool Remove(const FSoftObjectPath& InModel, FName InOutput, ECharacterTextureOrigin InOrigin);

	/**
	 * Removes every entry of the model InModel that was not synthesized, as when the inputs it was made for change. An entry whose source key is
	 * InCurrentSourceKey was made for the current inputs and stays. Returns how many.
	 */
	UE_API int32 RemoveNonSynthesized(const FSoftObjectPath& InModel, FStringView InCurrentSourceKey = {});

	/** Bytes of all stored pixels, for logging and transaction size measurements. */
	UE_API int64 GetPayloadSize() const;

	/** Whether no texture is stored. */
	UE_API bool IsEmpty() const;
};

#undef UE_API
