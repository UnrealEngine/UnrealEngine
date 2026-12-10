// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/TextureDefines.h"
#include "Engine/TextureSourceBlock.h"
#include "ImageCore.h"
#include "Misc/Guid.h"
#include "Serialization/EditorBulkData.h"
#include "UObject/ObjectMacros.h"

#if WITH_EDITOR
#include "Templates/DontCopy.h"
#endif

#include "TextureSource.generated.h"

#define UE_API RENDERCOOKER_API

class FFeedbackContext;
class FOutputDevice;
class IImageWrapperModule;
class UTexture;

USTRUCT()
struct FTextureSourceLayerColorInfo
{
	GENERATED_USTRUCT_BODY();

	/** Per channel min value of the colors for all blocks in mip0 in linear space */
	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	FLinearColor ColorMin = FLinearColor(EForceInit::ForceInitToZero);

	/** Per channel max value of the colors for all blocks in mip0 in linear space */
	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	FLinearColor ColorMax = FLinearColor(EForceInit::ForceInitToZero);
};

/**
 * Texture source data management.
 */
USTRUCT()
struct FTextureSource
{
	GENERATED_USTRUCT_BODY()

	/** Default constructor. */
	UE_API FTextureSource();

	// should match ERawImageFormat::GetBytesPerPixel
	UE_API static int64 GetBytesPerPixel(ETextureSourceFormat Format);
	// should match ERawImageFormat::IsHDR
	inline static bool IsHDR(ETextureSourceFormat Format) { return UE::TextureDefines::IsHDR(Format); }
	
	enum class ELockState : uint8
	{
		None,
		ReadOnly,
		ReadWrite
	};

#if WITH_EDITOR
	// FwdDecl for member structs
	struct FMipData;

	UE_API void InitBlocked(const ETextureSourceFormat* InLayerFormats,
		const FTextureSourceBlock* InBlocks,
		int32 InNumLayers,
		int32 InNumBlocks,
		const uint8** InDataPerBlock);

	UE_API void InitBlocked(const ETextureSourceFormat* InLayerFormats,
		const FTextureSourceBlock* InBlocks,
		int32 InNumLayers,
		int32 InNumBlocks,
		UE::Serialization::FEditorBulkData::FSharedBufferWithID NewData);

	UE_API void InitLayered(
		int32 NewSizeX,
		int32 NewSizeY,
		int32 NewNumSlices,
		int32 NewNumLayers,
		int32 NewNumMips,
		const ETextureSourceFormat* NewLayerFormat,
		const uint8* NewData = NULL
		);

	UE_API void InitLayered(
		int32 NewSizeX,
		int32 NewSizeY,
		int32 NewNumSlices,
		int32 NewNumLayers,
		int32 NewNumMips,
		const ETextureSourceFormat* NewLayerFormat,
		UE::Serialization::FEditorBulkData::FSharedBufferWithID NewData
	);

	/**
	 * Initialize the source data with the given size, number of mips, and format.
	 * @param NewSizeX - Width of the texture source data.
	 * @param NewSizeY - Height of the texture source data.
	 * @param NewNumSlices - The number of slices in the texture source data.
	 * @param NewNumMips - The number of mips in the texture source data.
	 * @param NewFormat - The format in which source data is stored.
	 * @param NewData - [optional] The new source data.
	 */
	UE_API void Init(
		int32 NewSizeX,
		int32 NewSizeY,
		int32 NewNumSlices,
		int32 NewNumMips,
		ETextureSourceFormat NewFormat,
		const uint8* NewData = NULL
		);
	
	/**
	* Init and copy in texture bits from Image
	* 
	* @param Image -  Image to initialize with
	*
	* FImageView has gamma information too that is lost
	* TextureSource does not store gamma information (it's in the owning Texture)
	* this function does NOT set Texture->SRGB , you must do so!
	*
	* Init() does UseHashAsGuid
	* Init() must be done inside PreEdit/PostEdit on the owning Texture
	*
	*/
	UE_API void Init(const FImageView & Image);

	/**
	 * Initialize the source data with the given size, number of mips, and format.
	 * @param NewSizeX - Width of the texture source data.
	 * @param NewSizeY - Height of the texture source data.
	 * @param NewNumSlices - The number of slices in the texture source data.
	 * @param NewNumMips - The number of mips in the texture source data.
	 * @param NewFormat - The format in which source data is stored.
	 * @param NewData - The new source data.
	 */
	UE_API void Init(
		int32 NewSizeX,
		int32 NewSizeY,
		int32 NewNumSlices,
		int32 NewNumMips,
		ETextureSourceFormat NewFormat,
		UE::Serialization::FEditorBulkData::FSharedBufferWithID NewData
	);

	/**
	 * Initializes the source data for a 2D texture with a full mip chain.
	 * @param NewSizeX - Width of the texture source data.
	 * @param NewSizeY - Height of the texture source data.
	 * @param NewFormat - Format of the texture source data.
	 */
	UE_API void Init2DWithMipChain(
		int32 NewSizeX,
		int32 NewSizeY,
		ETextureSourceFormat NewFormat
		);

	UE_API void InitLayered2DWithMipChain(
		int32 NewSizeX,
		int32 NewSizeY,
		int32 NewNumLayers,
		const ETextureSourceFormat* NewFormat
	);

	/**
	 * Initializes the source data for a cubemap with a full mip chain.
	 * @param NewSizeX - Width of each cube map face.
	 * @param NewSizeY - Height of each cube map face.
	 * @param NewFormat - Format of the cube map source data.
	 */
	UE_API void InitCubeWithMipChain(
		int32 NewSizeX,
		int32 NewSizeY,
		ETextureSourceFormat NewFormat
		);

	/**
	 * Initialize the source data with the given size, number of mips, and format.
	 * @param NewSizeX - Width of the texture source data.
	 * @param NewSizeY - Height of the texture source data.
	 * @param NewNumMips - The number of mips in the texture source data.
	 * @param NewFormat - The format in which source data is stored.
	 * @param NewSourceData -The new source data.
	 * @param NewSourceFormat -The compression format of the new source data.
	 */
	UE_API void InitWithCompressedSourceData(
		int32 NewSizeX,
		int32 NewSizeY,
		int32 NewNumMips,
		ETextureSourceFormat NewFormat,
		const TArrayView64<uint8> NewSourceData,
		ETextureSourceCompressionFormat NewSourceFormat
	);

	/**
	 * Initialize the source data with the given size, number of mips, and format.
	 * @param NewSizeX - Width of the texture source data.
	 * @param NewSizeY - Height of the texture source data.
	 * @param NewNumMips - The number of mips in the texture source data.
	 * @param NewFormat - The format in which source data is stored.
	 * @param NewSourceData -The new source data.
	 * @param NewSourceFormat -The compression format of the new source data.
	 */
	UE_API void InitWithCompressedSourceData(
		int32 NewSizeX,
		int32 NewSizeY,
		int32 NewNumMips,
		ETextureSourceFormat NewFormat,
		UE::Serialization::FEditorBulkData::FSharedBufferWithID NewSourceData,
		ETextureSourceCompressionFormat NewSourceFormat
	);

	/** Make a copy with a torn-off BulkData that has the same Guid used for DDC as this->BulkData */
	UE_API FTextureSource CopyTornOff() const;
	
	/** PNG Compresses the source art if possible or tells the bulk data to zlib compress when it saves out to disk. */
	UE_API void Compress();

	/** Force the GUID to change even if mip data has not been modified.
	This should be avoided; typically let the data hash be used as guid to uniquely identify the data. */
	UE_API void ForceGenerateGuid();

	/** Use FMipLock to encapsulate a locked mip */

	/** Lock a mip for reading. */
	UE_API const uint8* LockMipReadOnly(int32 BlockIndex, int32 LayerIndex, int32 MipIndex);

	/** Lock a mip for editing.
	Note that Lock/Unlock for edit automatically does UseHashAsGuid. */
	UE_API uint8* LockMip(int32 BlockIndex, int32 LayerIndex, int32 MipIndex);

	/** Unlock a mip. */
	UE_API void UnlockMip(int32 BlockIndex, int32 LayerIndex, int32 MipIndex);

	/** Retrieve a copy of the data for a particular mip.  Prefer GetMipImage. */
	UE_API bool GetMipData(TArray64<uint8>& OutMipData, int32 BlockIndex, int32 LayerIndex, int32 MipIndex, class IImageWrapperModule* ImageWrapperModule = nullptr);
	
	/** Legacy API that defaults to LayerIndex 0.  Prefer GetMipImage. */
	inline bool GetMipData(TArray64<uint8>& OutMipData, int32 MipIndex, class IImageWrapperModule* ImageWrapperModule = nullptr)
	{
		return GetMipData(OutMipData, 0, 0, MipIndex, ImageWrapperModule);
	}

	/** Retrieve a copy of the MipData as an FImage.  Uses LockMip.  Allocates OutImage and copies into it. */
	UE_API bool GetMipImage(FImage & OutImage, int32 BlockIndex, int32 LayerIndex, int32 MipIndex);
	
	/** Retrieve a copy of the MipData as an FImage */
	inline bool GetMipImage(FImage & OutImage, int32 MipIndex)
	{
		return GetMipImage(OutImage, 0, 0, MipIndex);
	}

	/** Returns a FMipData structure that wraps around the entire mip chain for read only operations. This is more efficient than calling the above method once per mip. */
	UE_API FMipData GetMipData(class IImageWrapperModule* ImageWrapperModule);

	/** Get ImageInfo of one mip.  Does not require locking the mips, or accessing the payload data.
	Returns false if the requested indexes were out of bounds, true if successful and fills OutImageInfo. **/
	UE_API bool GetMipImageInfo(FImageInfo & OutImageInfo, int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const;

	/** Computes the size of a single mip in bytes.  Same size as the image in GetMipImageInfo.
	See also: CalcMipOffset. */
	UE_API int64 CalcMipSize(int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const;
	
	/** Retrieve the size and offset for a source mip. The size includes all slices. */
	UE_API int64 CalcMipOffset(int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const;

	/** Computes the number of bytes per-pixel. */
	UE_API int64 GetBytesPerPixel(int32 LayerIndex = 0) const;

	/** Return true if the source XY size is power-of-2.  Does not check Z size for volumes.  */
	UE_API bool IsBlockPowerOfTwo(int32 BlockIndex) const;
	UE_API bool AreAllBlocksPowerOfTwo() const;

	/** Returns true if source art is available. */
	UE_API bool IsValid() const;

	/** Access the given block */
	UE_API void GetBlock(int32 Index, FTextureSourceBlock& OutBlock) const;

	/** Logical size of the texture includes all blocks */
	UE_API FIntPoint GetLogicalSize() const;

	/** Size of texture in blocks */
	UE_API FIntPoint GetSizeInBlocks() const;
	
	/* Total number of pixels in the top mip level over all blocks+layers.
	This is the pixel count of the source data, not the size of the built virtual canvas. */
	UE_API int64 GetTotalTopMipPixelCount() const;

	/** Returns the unique ID string for this source art. */
	UE_API FString GetIdString() const;

	/** Returns the compression format of the source data in string format for use with the UI. */
	UE_API FString GetSourceCompressionAsString() const;

	/** Returns the compression format of the source data in enum format.
	Note "compression" here means the image format of the BulkData (eg. JPEG/PNG), not whether or not the BulkData has Oodle LZ Compression. */
	inline ETextureSourceCompressionFormat GetSourceCompression() const { return CompressionFormat; }
	inline bool IsSourceCompressed() const { return GetSourceCompression() != ETextureSourceCompressionFormat::TSCF_None; }
	UE_API void RemoveCompression();

	/** Get GammaSpace for this Source (asks owner) */
	UE_API EGammaSpace GetGammaSpace(int LayerIndex) const;
	
	/** Get TextureClass for this Source (asks owner) */
	UE_API ETextureClass GetTextureClass() const;

	/** Get mipped number of slices (volumes mip but arrays don't) */
	UE_API int GetMippedNumSlices(int NumSlices,int MipIndex) const;

	/** Support for copy/paste */
	UE_API void ExportCustomProperties(FOutputDevice& Out, uint32 Indent);
	UE_API void ImportCustomProperties(const TCHAR* SourceText, FFeedbackContext* Warn);

	/** Trivial accessors. These will only give values for Block0 so may not be correct for UDIM/multi-block textures, use GetBlock() for this case. */
	inline FGuid GetPersistentId() const { return BulkData.GetIdentifier(); }
	/** GetId() returns a hash of the Id member (data hash) and also the attributes of the Source.
	( GetId does not just return Id ) **/
	UE_API FGuid GetId() const;
	inline int64 GetSizeX() const { return SizeX; }
	inline int64 GetSizeY() const { return SizeY; }
	inline int32 GetNumSlices() const { return NumSlices; }
	inline int32 GetNumMips() const { return NumMips; }
	inline int32 GetNumLayers() const { return NumLayers; }
	inline int32 GetNumBlocks() const { return Blocks.Num() + 1; }
	inline ETextureSourceFormat GetFormat(int32 LayerIndex = 0) const { return (LayerIndex == 0) ? Format : LayerFormat[LayerIndex]; }
	
	// Warning: bLongLatCubemap is not correct.  LongLat Cubemaps often have bLongLatCubemap == false
	// bLongLatCubemap is sometimes set to true for cube arrays to disambiguate the case of 6 longlat cubemaps in an array
	UE_API bool IsCubeOrCubeArray() const;
	UE_API bool IsVolume() const;
	UE_API bool IsLongLatCubemap() const;
	// returns volume depth, or 1 if not a volume
	UE_API int GetVolumeSizeZ() const;

	//note: simple queries on BulkData are not taking the BulkDataLock , nor does BulkData internally mutex protect these
	inline int64 GetSizeOnDisk() const { return BulkData.GetPayloadSize(); }
	inline bool HasPayloadData() const { return BulkData.HasPayloadData(); } // this is the same as GetSizeOnDisk() != 0
	
	/** Reset the source to empty, frees all memory. */
	UE_API void Reset();

	// Apply a visitor to the bulkdata : prefer GetBulkDataPayload() instead.
	UE_API void OperateOnLoadedBulkData(TFunctionRef<void (const FSharedBuffer& BulkDataBuffer)> Operation);

	// GetBulkDataPayload returns the raw bulkdata memory in compressed form, not decompressed (use LockMip or GetMipData for that)
	//	the shared buffer should be treated as read only!
	//	to modify, make a copy and call Init() on the source with the changed copy
	UE_API FSharedBuffer GetBulkDataPayload();

	/** Sets the GUID to use, and whether that GUID is actually a hash of some data. */
	UE_API void SetId(const FGuid& InId, bool bInGuidIsHash);

	inline int64 CalcMipSize(int32 MipIndex) const { return CalcMipSize(0, 0, MipIndex); }
	/** Lock a mip for reading. */
	inline const uint8* LockMipReadOnly(int32 MipIndex) { return LockMipReadOnly(0, 0, MipIndex); }
	/** Lock a mip for editing. */
	inline uint8* LockMip(int32 MipIndex) { return LockMip(0, 0, MipIndex); }
	inline void UnlockMip(int32 MipIndex) { UnlockMip(0, 0, MipIndex); }

	inline void SetOwner(UTexture* InOwner) { Owner = InOwner; }

	struct FMipAllocation
	{
		/** Create an empty object */
		FMipAllocation() = default;
		/** Take a read only FSharedBuffer, will allocate a new buffer and copy from this if Read/Write access is requested */
		FMipAllocation(FSharedBuffer SrcData);

		// Do not actually do anything for copy constructor or assignments, this is required for as long as
		// we need to support the old bulkdata code path (although previously storing these allocations as
		// raw pointers would allow it to be assigned, this would most likely cause a mismatch in lock counts,
		// either in FTextureSource or the underlying bulkdata and was never actually safe)
		FMipAllocation(const FMipAllocation&) {}
		FMipAllocation& operator =(const FMipAllocation&) { return *this; }

		// We do allow rvalue assignment
		UE_API FMipAllocation(FMipAllocation&&);
		UE_API FMipAllocation& operator =(FMipAllocation&&);

		~FMipAllocation() = default;

		/** Release all currently owned data and return the object to the default state */
		void Reset();

		/** Returns true if the object contains no data */
		bool IsNull() const { return ReadOnlyReference.IsNull(); }

		/** Returns the overall size of the data in bytes */
		int64 GetSize() const { return ReadOnlyReference.GetSize(); }

		/** Returns a FSharedBuffer that contains the current texture data but cannot be directly modified */
		const FSharedBuffer& GetDataReadOnly() const { return ReadOnlyReference; }

		/** Returns a pointer that contains the current texture data and can be written to */
		FMutableMemoryView GetDataReadWriteView();

		/** Returns the internal FSharedBuffer and relinquish ownership, used to transfer the data to virtualized bulkdata */
		FSharedBuffer Release();

	private:
		void CreateReadWriteBuffer(const void* SrcData, int64 DataLength);

		struct FDeleterFree
		{
			void operator()(uint8* Ptr) const
			{
				if (Ptr)
				{
					FMemory::Free(Ptr);
				}
			}
		};

		FSharedBuffer					ReadOnlyReference;
		TUniquePtr<uint8, FDeleterFree>	ReadWriteBuffer;
	};

	/** Structure that encapsulates the decompressed texture data and can be accessed per mip */
	struct FMipData
	{
		/** Allow the copy constructor by rvalue*/
		FMipData(FMipData&& Other)
			: TextureSource(Other.TextureSource)
		{
			MipData = MoveTemp(Other.MipData);
		}

		~FMipData() = default;

		/** Disallow everything else so we don't get duplicates */
		FMipData() = delete;
		FMipData(const FMipData&) = delete;
		FMipData& operator=(const FMipData&) = delete;
		FMipData& operator=(FMipData&& Other) = delete;

		/** Get a copy of a given texture mip, to be stored in OutMipData */
		UE_API bool GetMipData(TArray64<uint8>& OutMipData, int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const;

		/** 
		 * Access the given texture mip in the form of a read only FSharedBuffer.
		 * This method does not make a copy of the mip but instead returns a view.
		 * The returned buffer will keep a ref count on the original full mip chain
		 * allocation, so will remain valid even after the FMipData object has been 
		 * destroyed.
		 */
		UE_API FSharedBuffer GetMipData(int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const;
		UE_API FSharedBuffer GetMipDataWithInfo(int32 InBlockIndex, int32 InLayerIndex, int32 InMipIndex, FImageInfo& OutMipImageInfo) const;

		// note: FImageView does not hold a ref on the FSharedBuffer memory it points at
		//	you must keep the FMipData around or hold a ref on the FSharedBuffer elsewhere
		inline FImageView GetMipDataImageView(int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const
		{
			FImageInfo Info;
			FSharedBuffer Buffer = GetMipDataWithInfo(BlockIndex,LayerIndex,MipIndex,Info);
			return FImageView(Info,const_cast<void *>(Buffer.GetData()));
		}

		inline bool IsValid() const { return !MipData.IsNull(); }

		inline void ResetData() { MipData.Reset(); }

		inline FSharedBuffer GetData() const { return MipData; }

	private:
		// We only want to allow FTextureSource to create FMipData objects
		friend struct FTextureSource;

		UE_API FMipData(const FTextureSource& InSource, FSharedBuffer InData);

		const FTextureSource& TextureSource;
		FSharedBuffer MipData;
	};
	
	/**
	* FMipLock to encapsulate a locked mip - acquires the lock in construct and unlocks in destruct.
	* 
	* Be very careful! Locking as ReadOnly will still get you a mutable ImageView! Altering a read only mip
	* has consequences!
	*/
	struct FMipLock
	{
		// constructor locks the mip (can fail, check IsValid())
		UE_API FMipLock(ELockState InLockState,FTextureSource * InTextureSource,int32 InBlockIndex, int32 InLayerIndex, int32 InMipIndex);
		UE_API FMipLock(ELockState InLockState,FTextureSource * InTextureSource,int32 InMipIndex);
		
		// move constructor
		UE_API FMipLock(FMipLock&&);

		// destructor unlocks
		UE_API ~FMipLock();
		
		ELockState LockState;
		FTextureSource * TextureSource;
		int32 BlockIndex;
		int32 LayerIndex;
		int32 MipIndex;
		FImageView Image;

		const void * GetRawData() const
		{
			check( LockState != ELockState::None );
			return Image.RawData;
		}
		void * GetMutableData() const
		{
			check( LockState == ELockState::ReadWrite );
			return Image.RawData;
		}
		int64 GetDataSize() const { return Image.GetImageSizeBytes(); }

		bool IsValid() const
		{
			// two criteria should be the same :
			bool bNotNull = Image.RawData != nullptr;
			bool bNotNone = LockState != ELockState::None;
			check( bNotNull == bNotNone );
			return bNotNull;
		}

	private:
		
		// no copying or default construct
		FMipLock() = delete;
		FMipLock(const FMipLock&) = delete;
		FMipLock& operator=(const FMipLock&) = delete;
		FMipLock& operator=(FMipLock&& Other) = delete;
	};
#endif // WITH_EDITOR

private:
	/** Allow UTexture access to internals. */
	friend class UTexture;
	friend struct FTextureBuildData;
	friend class UTexture2D;
	friend class UTextureCube;
	friend class UVolumeTexture;
	friend class UTexture2DArray;
	friend class UTextureCubeArray;

#if WITH_EDITOR
	/** BulkDataLock protects simultaneous access to BulkData ;
	BulkDataLock protects the BulkData, also LockState, NumLockedMips, LockedMipData.
	(eg. it protects the functions LockMip, GetMipData, Compress, Decompress, etc.)
	It does NOT protect scalar fields (eg. "SizeX").
	It is intended to allow multiple read-like threads to read from the same TextureSource.
	If you need to modify a TextureSource you must first manually flush all other threads that could be using it.
	eg. using BlockOnAnyAsyncBuild. */
	TDontCopy<FCriticalSection> BulkDataLock;
	/** Owner for associating BulkData with a package */
	UTexture* Owner;
	/** TextureClass == Owner->GetTextureClass(); a copy is kept here for torn-off **/
	ETextureClass TornOffTextureClass;
	/** if Owner != null, check Owner->GetGammaSpace , if it is null, use TornOffGammaSpace
	* do not check this directly, use GetGammaSpace. **/
	TArray<EGammaSpace, TInlineAllocator<1>> TornOffGammaSpace;
	/* For debugging : */
	FString TornOffOwnerName;
#endif
	/** The bulk source data. */
	UE::Serialization::FEditorBulkData BulkData;
	
	/** Number of mips that are locked. */
	uint32 NumLockedMips;

	/** The state of any lock being held on the mip data */
	ELockState LockState;

	void CheckTextureIsUnlocked(const TCHAR* DebugMessage);

#if WITH_EDITOR
	/** Pointer to locked mip data, if any. */
	FMipAllocation LockedMipData;

	// Internal implementation for locking the mip data, called by LockMipReadOnly or LockMip.
	FMutableMemoryView LockMipInternal(int32 BlockIndex, int32 LayerIndex, int32 MipIndex, ELockState RequestedLockState, FImageInfo & OutImageInfo);
		
	/** Returns the source data fully decompressed */
	// ImageWrapperModule is not used
	FSharedBuffer Decompress(class IImageWrapperModule* ImageWrapperModule = nullptr) const;
	/** Attempt to decompress the source data from a compressed format. All failures will be logged and result in the method returning false */
	FSharedBuffer TryDecompressData() const;
	/** Do TSCF_UEDELTA transform.  Returned buffer is same size as source.
	DoUEDeltaTransform( DoUEDeltaTransform(Buffer,true), false) == Buffer
	*/
	FSharedBuffer DoUEDeltaTransform(FSharedBuffer InBuffer,bool bForward) const;
		
	/* total size of source data in bytes */
	int64 CalcTotalSize() const;
	/* size of block in bytes, over all layers */
	int64 CalcBlockSize(int32 BlockIndex) const;
	int64 CalcLayerSize(int32 BlockIndex, int32 LayerIndex) const;
	int64 CalcBlockSize(const FTextureSourceBlock& Block) const;
	int64 CalcLayerSize(const FTextureSourceBlock& Block, int32 LayerIndex) const;
	
	void InitLayeredImpl(
		int32 NewSizeX,
		int32 NewSizeY,
		int32 NewNumSlices,
		int32 NewNumLayers,
		int32 NewNumMips,
		const ETextureSourceFormat* NewLayerFormat);

	void InitBlockedImpl(const ETextureSourceFormat* InLayerFormats,
		const FTextureSourceBlock* InBlocks,
		int32 InNumLayers,
		int32 InNumBlocks);

	bool EnsureBlocksAreSorted();

public:
	// UpdateChannelLinearMinMax runs FImageCore::ComputeChannelLinearMinMax on all blocks and layers (but only mip0), returns false
	//   if the source was unable to be locked and leaves the channel minmax as unknown. 
	// Compute just gets the values and leaves the cached minax in the Source untouched.
	UE_API bool UpdateChannelLinearMinMax();
	UE_API bool ComputeChannelLinearMinMax(int32 InLayerIndex, FLinearColor& OutMinColor, FLinearColor& OutMaxColor) const;

	UE_API void GetLayerColorInfo(TArray<FTextureSourceLayerColorInfo> & OutLayerColorInfo) const;
	UE_API void SetLayerColorInfo(const TArray<FTextureSourceLayerColorInfo> & InLayerColorInfo);
	UE_API void ResetLayerColorInfo();
	UE_API bool HasLayerColorInfo() const;

	// As per UpdateChannelLinearMinMax(), except acts on incoming new data rather than locking existing mips.
	// InNewTextureData must be uncompressed
	// UpdateChannelMinMaxFromIncomingTextureData does not use the BulkData or CompressionFormat on the TextureSource
	//	but it does use the dimensions/blocks/etc. they must be set before calling this.
	// returns true/false for success/failure.
	// failure may occur if the size of InNewTextureData does not match the dimensions set in the Texturesource
	UE_API bool UpdateChannelMinMaxFromIncomingTextureData(FMemoryView InNewTextureData);

	/** Uses a hash as the GUID, useful to prevent creating new GUIDs on load for legacy assets.
	This is automatically done by Init() and Mip Lock/Unlock.  New textures should always have the data hash as Id. */
	UE_API void UseHashAsGuid();
#endif // WITH_EDITOR

private:

#if WITH_EDITORONLY_DATA
	/** GUID used to track changes to the source data.
	Typically with UseHashAsGuid , this "Id" is the hash of the BulkData.
	Note that GetId() is not == Id. */
	UPROPERTY(VisibleAnywhere, Category=TextureSource)
	FGuid Id;

	/** Position of texture block0, only relevant if source has multiple blocks */
	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	int32 BaseBlockX;

	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	int32 BaseBlockY;

	/** Width of the texture. */
	UPROPERTY(VisibleAnywhere, Category=TextureSource)
	int32 SizeX;

	/** Height of the texture. */
	UPROPERTY(VisibleAnywhere, Category=TextureSource)
	int32 SizeY;

	/** Depth (volume textures) or faces (cube maps). */
	UPROPERTY(VisibleAnywhere, Category=TextureSource)
	int32 NumSlices;

	/** Number of mips provided as source data for the texture. */
	UPROPERTY(VisibleAnywhere, Category=TextureSource)
	int32 NumMips;

	/** Number of layers (for multi-layered virtual textures) provided as source data for the texture. */
	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	int32 NumLayers;

	/** RGBA8 source data is optionally compressed as PNG. 
	Deprecated, use CompressionFormat instead.  To be removed.
	Deprecated uproperties are loaded but not saved. */
	UPROPERTY()
	bool bPNGCompressed_DEPRECATED;

	/**
	 * Source represents a cubemap in long/lat format, will have only 1 slice per cube, rather than 6 slices.
	 * Not needed for non-array cubemaps, since we can just look at NumSlices == 1 or 6
	 * But for cube arrays, no way of determining whether NumSlices=6 means 1 cubemap, or 6 long/lat cubemaps
	 */
	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	bool bLongLatCubemap;

	/** Compression format that source data is stored as. */
	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	TEnumAsByte<enum ETextureSourceCompressionFormat> CompressionFormat;

	/** Uses hash instead of guid to identify content to improve DDC cache hit. */
	UPROPERTY(VisibleAnywhere, Category=TextureSource)
	bool bGuidIsHash;

	/** Per layer color info. If this is empty we don't have the data, otherwise count is == NumLayers.
	Protected by BulkDataLock for thread safety.  Use Get/Set accessors which do the locking for you.*/
	UPROPERTY(VisibleAnywhere, Category=TextureSource)
	TArray<FTextureSourceLayerColorInfo> LayerColorInfo_LockProtected;

	/** Format in which the source data is stored. */
	UPROPERTY(VisibleAnywhere, Category=TextureSource)
	TEnumAsByte<enum ETextureSourceFormat> Format;

	/** For multi-layered sources, each layer may have a different format (in this case LayerFormat[0] == Format) . */
	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	TArray< TEnumAsByte<enum ETextureSourceFormat> > LayerFormat;

	/**
	 * All sources have 1 implicit block defined by BaseBlockXY/SizeXY members.  Textures imported as UDIM may have additional blocks defined here.
	 * These are stored sequentially in the source's bulk data.
	 */
	UPROPERTY(VisibleAnywhere, Category = TextureSource)
	TArray<FTextureSourceBlock> Blocks;

	/**
	 * Offsets of each block (including Block0) in the bulk data.
	 * Blocks are not necessarily stored in order, since block indices are sorted by X/Y location.
	 * For non-UDIM textures, this will always have a single entry equal to 0
	 */
	UPROPERTY()
	TArray<int64> BlockDataOffsets;

#endif // WITH_EDITORONLY_DATA
};

#undef UE_API
