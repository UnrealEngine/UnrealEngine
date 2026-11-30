// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Containers/IndirectArray.h"
#include "PixelFormat.h"
#include "UObject/ObjectMacros.h"

#if WITH_EDITORONLY_DATA
#include "DerivedDataCacheKeyProxy.h"
#include "IO/IoHash.h"
#include "Misc/Guid.h"
#include "Misc/TVariant.h"
#endif

#include "TexturePlatformData.generated.h"

#define UE_API ENGINECORE_API

class ITextureCompressorModule;
class UTexture;
struct FTexture2DMipMap;
struct FTextureBuildSettings;
namespace FOodleDataCompression { enum class ECompressor : uint8; enum class ECompressionLevel : int8; }

#if WITH_EDITORONLY_DATA
namespace UE::DerivedData { struct FValueId; }
#endif

enum
{
	/**
	*	The number of mips to store "inline". This is the number of mips, counting from the smallest, that are
	*	always loaded and never streamed.
	*/
	NUM_INLINE_DERIVED_MIPS = 7,
};

/**
 * Optional extra fields for texture platform data required by some platforms.
 * Data in this struct is only serialized if the struct's value is non-default.
 */
struct FOptTexturePlatformData
{
	/** Arbitrary extra data that the runtime may need. */
	uint32 ExtData;
	/** Number of mips making up the mip tail, which must always be resident */
	uint32 NumMipsInTail;

	FOptTexturePlatformData()
		: ExtData(0)
		, NumMipsInTail(0)
	{}

	inline bool operator == (FOptTexturePlatformData const& RHS) const 
	{
		return ExtData == RHS.ExtData
			&& NumMipsInTail == RHS.NumMipsInTail;
	}

	inline bool operator != (FOptTexturePlatformData const& RHS) const
	{
		return !(*this == RHS);
	}

	friend inline FArchive& operator << (FArchive& Ar, FOptTexturePlatformData& Data)
	{
		Ar << Data.ExtData;
		Ar << Data.NumMipsInTail;
		return Ar;
	}
};

/**
 * Platform-specific data used by the texture resource at runtime.
 */
USTRUCT()
struct FTexturePlatformData
{
	GENERATED_USTRUCT_BODY()

	/** Width of the texture. */
	int32 SizeX;
	/** Height of the texture. */
	int32 SizeY;
	/** Packed bits [b31: CubeMap], [b30: HasOptData], [b29-0: NumSlices]. See bit masks below. */
	uint32 PackedData;
	/** Format in which mip data is stored. */
	EPixelFormat PixelFormat;
	/** Additional data required by some platforms.*/
	FOptTexturePlatformData OptData;
	/** Mip data or VT data. one or the other. */
	TIndirectArray<struct FTexture2DMipMap> Mips;
	struct FVirtualTextureBuiltData* VTData=nullptr;

	/** This is only valid if the texture availability is CPU only, see GetHasCpuCopy() */
	TRefCountPtr<const struct FSharedImage> CPUCopy;

#if WITH_EDITORONLY_DATA

	// When in the editor we have some data that is stored in the derived data
	// that we don't want to save in the runtime cooked data:
	// 1. bSourceMipsAlphaDetected - this is part of the calculation for whether to choose
	//		e.g. BC1 or BC3.
	// 2. Interim hash data for cook diff tags - this is used for diff tracking for hunting down
	//		determinism issues.
	// We only have this data if the textures were rebuilt after adding it (I didn't invalidate the ddc for this),
	// hence bSourceMipsAlphaDetectedValid. The Hashes are zero if the data isn't present. 
	uint64 PreEncodeMipsHash=0; // XxHash64

	/** The key associated with this derived data. */
	TVariant<FString, UE::DerivedData::FCacheKeyProxy> DerivedDataKey;

	// Stores information about how we generated this encoded texture.
	// Mostly relevant to Oodle, however notably does actually tell
	// you _which_ encoder was used.
	struct FTextureEncodeResultMetadata
	{
		// Returned from ITextureFormat
		FName Encoder;

		// This is the format the texture will be using on the device so that when
		// we decode for viewing we know what it originally was. In some cases this can only be known
		// if we have source alpha information so it might remain PF_Unknown even when bIsValid is true.
		EPixelFormat EncodedFormat = PF_Unknown;

		// This struct is not always filled out, allow us to check for invalid data.
		bool bIsValid = false;

		// If this is false, the remaining fields are invalid (as encode speed governs
		// the various Oodle specific values right now.)
		bool bSupportsEncodeSpeed = false;

		// If true, then the encoding settings were overridden in the texture editor
		// for encoding experimentation, and thus RDOSource and EncodeSpeed should 
		// be ignored.
		bool bWasEditorCustomEncoding = false;

		enum class OodleRDOSource : uint8
		{
			Default,	// We defaulted back to the project settings
			LODGroup,	// We used the LCA off the LOD group to generate a lambda
			Texture,	// We used the LCA off the texture to generate a lambda.
		};

		OodleRDOSource RDOSource = OodleRDOSource::Default;

		// The resulting RDO lambda, 0 means no RDO.
		uint8 OodleRDO = 0;

		// enum ETextureEncodeEffort
		uint8 OodleEncodeEffort = 0;

		// enum ETextureUniversalTiling
		uint8 OodleUniversalTiling = 0;

		// Which encode speed we ended up using. Must be either ETextureEncodeSpeed::Final or ETextureEncodeSpeed::Fast.
		uint8 EncodeSpeed = 0;
	};

	FTextureEncodeResultMetadata ResultMetadata;

	struct FStructuredDerivedDataKey
	{
		FIoHash TilingBuildDefinitionKey; // All zeroes if not shared linear tiling
		FIoHash DeTilingBuildDefinitionKey; // All zeroes if not tiled.
		FIoHash DecodeBuildDefinitionKey; // All zeroes if not decoding for pc.
		FIoHash BuildDefinitionKey;
		FGuid SourceGuid;
		FGuid CompositeSourceGuid;

		bool operator==(const FStructuredDerivedDataKey& Other) const
		{
			return	DecodeBuildDefinitionKey == Other.DecodeBuildDefinitionKey && 
					TilingBuildDefinitionKey == Other.TilingBuildDefinitionKey && 
					DeTilingBuildDefinitionKey == Other.DeTilingBuildDefinitionKey &&
					BuildDefinitionKey == Other.BuildDefinitionKey && 
					SourceGuid == Other.SourceGuid && 
					CompositeSourceGuid == Other.CompositeSourceGuid;
		}

		bool operator!=(const FStructuredDerivedDataKey& Other) const
		{
			return	DecodeBuildDefinitionKey != Other.DecodeBuildDefinitionKey ||
					DeTilingBuildDefinitionKey != Other.DeTilingBuildDefinitionKey ||
					TilingBuildDefinitionKey != Other.TilingBuildDefinitionKey || 
					BuildDefinitionKey != Other.BuildDefinitionKey || 
					SourceGuid != Other.SourceGuid || 
					CompositeSourceGuid != Other.CompositeSourceGuid;
		}
	};

	/** 
		The keys for both types of fetches. We assume that uniqueness
	*	for that is equivalent to uniqueness if we use both FetchFirst and FetchOrBuild. This
	*	is used as the key in to CookedPlatformData, as well as to determine if we need to recache.
	*	Note that since this is read on the game thread constantly in CachePlatformData, it
	*	must be written to on the game thread to avoid false recaches.
	*/
	TVariant<FString, FStructuredDerivedDataKey> FetchOrBuildDerivedDataKey;
	TVariant<FString, FStructuredDerivedDataKey> FetchFirstDerivedDataKey;

	/** Async cache task if one is outstanding. */
	struct FTextureAsyncCacheDerivedDataTask* AsyncTask;

#endif

	/** Default constructor. */
	UE_API FTexturePlatformData();

	/** Out of line: FTexture2DMipMap and FSharedImage are only forward declared here. */
	UE_API FTexturePlatformData(const FTexturePlatformData&);
	UE_API FTexturePlatformData& operator=(const FTexturePlatformData&);

	/** Destructor. */
	UE_API ~FTexturePlatformData();

private:
	static constexpr uint32 BitMask_CubeMap    = 1u << 31u;
	static constexpr uint32 BitMask_HasOptData = 1u << 30u;
	static constexpr uint32 BitMask_HasCpuCopy = 1u << 29u;
	static constexpr uint32 BitMask_NumSlices  = BitMask_HasCpuCopy - 1u;

public:
	/** Return whether TryLoadMips() would stall because async loaded mips are not yet available. */
	UE_API bool IsReadyForAsyncPostLoad() const;

	/**
	 * Try to load mips from the derived data cache.
	 * @param FirstMipToLoad - The first mip index to load.
	 * @param OutMipData -	Must point to an array of pointers with at least
	 *						Texture.Mips.Num() - FirstMipToLoad + 1 entries. Upon
	 *						return those pointers will contain mip data.
	 * @param DebugContext - A string used for debug tracking and logging. Usually Texture->GetPathName()
	 * @returns true if all requested mips have been loaded.
	 */
	UE_API bool TryLoadMips(int32 FirstMipToLoad, void** OutMipData, FStringView DebugContext);
	UE_API bool TryLoadMipsWithSizes(int32 FirstMipToLoad, void** OutMipData, int64 * OutMipSize, FStringView DebugContext);

	/** Serialization. */
	UE_API void Serialize(FArchive& Ar, class UTexture* Owner);

#if WITH_EDITORONLY_DATA
	UE_API FString GetDerivedDataMipKeyString(int32 MipIndex, const FTexture2DMipMap& Mip) const;
	UE_API static UE::DerivedData::FValueId MakeMipId(int32 MipIndex);
#endif // WITH_EDITORONLY_DATA

	/** 
	 * Serialization for cooked builds.
	 *
	 * @param Ar Archive to serialize with
	 * @param Owner Owner texture
	 * @param bStreamable set up serialization to stream some mips
	 * @param bSerializeMipData if false, no mip bulk data will be serialized.  This should only be false when an alternate All Mip Data Provider is attached.
	 */
	UE_API void SerializeCooked(FArchive& Ar, class UTexture* Owner, bool bStreamable, const bool bSerializeMipData);
	
	inline void SetPackedData(int32 InNumSlices, bool bInHasOptData, bool bInCubeMap, bool bInHasCpuCopy)
	{
		PackedData = (InNumSlices & BitMask_NumSlices) | (bInCubeMap ? BitMask_CubeMap : 0) | (bInHasOptData ? BitMask_HasOptData : 0) | (bInHasCpuCopy ? BitMask_HasCpuCopy : 0);
	}

	inline bool GetHasOptData() const
	{
		return (PackedData & BitMask_HasOptData) == BitMask_HasOptData;
	}

	inline void SetOptData(FOptTexturePlatformData Data)
	{
		// Set the opt data flag to true if the specified data is non-default.
		bool bHasOptData = Data != FOptTexturePlatformData();
		PackedData = (bHasOptData ? BitMask_HasOptData : 0) | (PackedData & (~BitMask_HasOptData));

		OptData = Data;
	}

	inline bool GetHasCpuCopy() const
	{
		return (PackedData & BitMask_HasCpuCopy) == BitMask_HasCpuCopy;
	}

	inline void SetHasCpuCopy(bool bInHasCpuCopy)
	{
		PackedData = (bInHasCpuCopy ? BitMask_HasCpuCopy : 0) | (PackedData & (~BitMask_HasCpuCopy));
	}

	inline bool IsCubemap() const
	{
		return (PackedData & BitMask_CubeMap) == BitMask_CubeMap; 
	}

	inline void SetIsCubemap(bool bCubemap)
	{
		PackedData = (bCubemap ? BitMask_CubeMap : 0) | (PackedData & (~BitMask_CubeMap));
	}
	
	inline int32 GetNumSlices() const 
	{
		return (int32)(PackedData & BitMask_NumSlices);
	}

	inline void SetNumSlices(int32 NumSlices)
	{
		PackedData = (NumSlices & BitMask_NumSlices) | (PackedData & (~BitMask_NumSlices));
	}

	inline int32 GetNumMipsInTail() const
	{
		return OptData.NumMipsInTail;
	}

	inline int32 GetExtData() const
	{
		return OptData.ExtData;
	}

#if WITH_EDITOR
	// Clears the data such that a new Cache() call can load new data in to the structure.
	void Reset();

	UE_API bool IsAsyncWorkComplete() const;

	// Compresses the texture using the given compressor and adds the result to the DDC.
	// This might not be synchronous, and might be called from a worker thread!
	//
	// If Compressor is 0, uses the default texture compressor module. Must be nonzero
	// if called from a worker thread.
	//
	// InFlags are ETextureCacheFlags.
	// InSettingsPerLayerFetchFirst can be nullptr - if not, then the caceh will check if
	// the corresponding texture exists in the DDC before trying the FetchOrBuild settings.
	// FetchFirst is ignored if forcerebuild is passed as a flag.
	// InSettingsPerLayerFetchOrBuild is required. If a texture matching the settings exists
	// in the ddc, it is used, otherwise it is built.
	void Cache(
		class UTexture& InTexture,
		const FTextureBuildSettings* InSettingsPerLayerFetchFirst,
		const FTextureBuildSettings* InSettingsPerLayerFetchOrBuild,
		const FTexturePlatformData::FTextureEncodeResultMetadata* OutResultMetadataPerLayerFetchFirst,
		const FTexturePlatformData::FTextureEncodeResultMetadata* OutResultMetadataPerLayerFetchOrBuild,
		uint32 InFlags,
		class ITextureCompressorModule* Compressor);
	UE_API void FinishCache();
	bool TryCancelCache();
	void CancelCache();
	UE_API bool TryInlineMipData(int32 FirstMipToLoad = 0, FStringView DebugContext=FStringView());
	void TouchStreamingMipDDCData(int32 InMipCount, FStringView DebugContext);
	UE_API TFuture<TTuple<uint64, uint64>> LaunchEstimateOnDiskSizeTask(
		FOodleDataCompression::ECompressor InOodleCompressor,
		FOodleDataCompression::ECompressionLevel InOodleCompressionLevel,
		uint32 InCompressionBlockSize,
		FStringView InDebugContext);
	bool AreDerivedMipsAvailable(FStringView Context) const;
	bool AreDerivedVTChunksAvailable(FStringView Context) const;
	UE_DEPRECATED(5.0, "Use AreDerivedMipsAvailable with the context instead.")
	bool AreDerivedMipsAvailable() const;
	UE_DEPRECATED(5.0, "Use AreDerivedVTChunksAvailable with the context instead.")
	bool AreDerivedVTChunksAvailable() const;

	// Bodies of the texture build. They live in RenderCooker and are called through ITextureBuildHost.
	bool IsAsyncWorkCompleteImpl() const;
	void FinishCacheImpl();
	bool TryInlineMipDataImpl(int32 FirstMipToLoad, FStringView DebugContext);
	bool LoadDerivedStreamingMipsImpl(int32 FirstMipToLoad, void** OutMipData, int64* OutMipSize, FStringView DebugContext, int32& NumMipsCached);
	TFuture<TTuple<uint64, uint64>> LaunchEstimateOnDiskSizeTaskImpl(
		FOodleDataCompression::ECompressor InOodleCompressor,
		FOodleDataCompression::ECompressionLevel InOodleCompressionLevel,
		uint32 InCompressionBlockSize,
		FStringView InDebugContext);
#endif

	/** Return the number of mips that are not streamable. */
	UE_API int32 GetNumNonStreamingMips(bool bIsStreamingPossible) const;
	/** Return the number of mips that streamable but not optional. */
	int32 GetNumNonOptionalMips() const;
	/** Return true if at least one mip can be loaded either from DDC or disk. */
	bool CanBeLoaded() const;

	// Only because we don't want to expose FVirtualTextureBuiltData
	UE_API int32 GetNumVTMips() const;
	UE_API EPixelFormat GetLayerPixelFormat(uint32 LayerIndex) const;

	/** Return the size of the texture pixel data in bytes, not including headers or alignment. */
	UE_API int64 GetPayloadSize(int32 MipBias) const;

private:

	bool CanUseCookedDataPath() const;
};

#undef UE_API
