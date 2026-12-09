// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/Object.h"

#include "RazerChromaAnimationAsset.generated.h"

#define UE_API RAZERCHROMADEVICES_API

class FDataValidationContext;

/**
 * Represents a single ".chroma" Razer animation file that can be played.
 */
UCLASS(MinimalAPI, BlueprintType, hidecategories = (Object), Meta = (DisplayName = "Razer Chroma Asset"))
class URazerChromaAnimationAsset : public UObject
{
	GENERATED_BODY()
public:

#if WITH_EDITOR
	/**
	 * Imports the data for this razer chroma asset from the given binary file buffer.
	 *
	 * @param InFileName	The name of the file that this is being imported from.
	 * @param Buffer		Pointer to the byte buffer of chroma animation data
	 * @param BufferEnd		Pointer to the end of the animation byte buffer
	 *
	 * @return				True if successfully imported, false otherwise.
	 */
	UE_API bool ImportFromFile(const FString& InFileName, const uint8*& Buffer, const uint8* BufferEnd);
#endif	// WITH_EDITOR

	/**
	* The name of this animation that Razer Chroma should consider.
	*
	* This is automatically set based on the .chroma animation file when imported, but you can rename it if you desire.
	* 
	* @see URazerChromaAnimationAsset::AnimationName
	*/
	UE_API const FString& GetAnimationName() const;

	/**
	* The raw byte data imported from the asset factory when reading a .chroma file.
	* Null if this asset stores its data compressed, in which case use DecompressAnimData instead.
	* 
	* @see URazerChromaAnimationAsset::RawData
	*/
	UE_API const uint8* GetAnimByteBuffer() const;
	
	/** True if this asset stores its .chroma file data compressed, and it must be read with DecompressAnimData. */
	UE_API bool IsAnimDataCompressed() const;

	/**
	* Decompresses this asset's .chroma file data into OutAnimData.
	*
	* Only call this when the data is about to be handed to the Razer Chroma API, and free OutAnimData
	* once that is done so that only the compressed copy stays resident.
	*
	* @return	True if OutAnimData now holds the full .chroma file data, false otherwise.
	*
	* @see URazerChromaAnimationAsset::CompressedData
	*/
	[[nodiscard]] UE_API bool DecompressAnimData(TArray<uint8>& OutAnimData) const;

protected:

#if WITH_EDITOR
	UE_API virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	/** Moves the .chroma file data between RawData and CompressedData to match bCompressAnimData. */
	void ApplyCompressionSetting();
#endif

	// TODO: This Animation Name should be unique asset types. We should make an editor name validator for it

	/**
	* The name of this animation that Razer Chroma should consider.
	* 
	* This is automatically set based on the .chroma animation file when imported, but you can rename it if you desire.
	*/
	UPROPERTY(EditAnywhere, NoClear, Category="Razer")
	FString AnimationName;
	
	/** 
	* The raw byte data imported from the asset factory when reading a .chroma file.
	*/
	UPROPERTY()
	TArray<uint8> RawData;

	/**
	* The .chroma file data, Oodle compressed. Only set when bCompressAnimData is true, in which case RawData is empty.
	*/
	UPROPERTY()
	TArray<uint8> CompressedData;

#if WITH_EDITORONLY_DATA
	/**
	* If true, the .chroma file data is stored compressed so that it uses less memory while loaded.
	* It is decompressed into a temporary buffer the first time the animation is opened by the Razer Chroma API.
	*/
	UPROPERTY(EditAnywhere, Category="Razer")
	bool bCompressAnimData = false;
#endif
};

#undef UE_API
