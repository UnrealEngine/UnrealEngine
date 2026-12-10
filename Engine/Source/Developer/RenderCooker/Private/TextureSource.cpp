// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderCooker/TextureSource.h"

#include "RHIDefinitions.h"
#include "Algo/Unique.h"
#include "Async/ParallelFor.h"
#include "Compression/OodleDataCompression.h"
#include "Engine/Texture.h"
#include "RenderAssetsLogs.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCoreDelta.h"
#include "ImageCoreUtils.h"
#include "Misc/FeedbackContext.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/Package.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "RenderCooker/TextureBuildData.h"

#if WITH_EDITOR
#include "DerivedDataBuildVersion.h"
#include "Math/GuardedInt.h"
#include "Misc/ScopeRWLock.h"
#include "TextureBuildUtilities.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(TextureSource)

/** Convert FTextureSource::ELockState to TCHAR* */
const TCHAR* LexToString(FTextureSource::ELockState State)
{
	switch (State)
	{
		case FTextureSource::ELockState::None:
			return TEXT("None");
		case FTextureSource::ELockState::ReadOnly:
			return TEXT("ReadOnly");
		case FTextureSource::ELockState::ReadWrite:
			return TEXT("WriteOnly");
		default:
			checkNoEntry();
			return TEXT("Unknown");
	}
}

/*------------------------------------------------------------------------------
	Texture source data.
------------------------------------------------------------------------------*/

FTextureSource::FTextureSource()
	: 
#if WITH_EDITOR
	  Owner(nullptr),
	  TornOffTextureClass(ETextureClass::Invalid),
#endif
	  NumLockedMips(0u)
	, LockState(ELockState::None)
#if WITH_EDITORONLY_DATA
	, BaseBlockX(0)
	, BaseBlockY(0)
	, SizeX(0)
	, SizeY(0)
	, NumSlices(0)
	, NumMips(0)
	, NumLayers(1) // Default to 1 so old data has the correct value
	, bPNGCompressed_DEPRECATED(false)
	, bLongLatCubemap(false)
	, CompressionFormat(TSCF_None)
	, bGuidIsHash(false)
	, Format(TSF_Invalid)
#endif // WITH_EDITORONLY_DATA
{
}

int64 FTextureSource::GetBytesPerPixel(ETextureSourceFormat Format)
{
	ERawImageFormat::Type RawFormat = FImageCoreUtils::ConvertToRawImageFormat(Format);
	return ERawImageFormat::GetBytesPerPixel(RawFormat);
}

#if WITH_EDITOR

bool FTextureSource::IsCubeOrCubeArray() const
{
	ETextureClass TextureClass = GetTextureClass();
	return TextureClass == ETextureClass::Cube || TextureClass == ETextureClass::CubeArray;
}

bool FTextureSource::IsVolume() const
{
	ETextureClass TextureClass = GetTextureClass();
	return TextureClass == ETextureClass::Volume;
}

bool FTextureSource::IsLongLatCubemap() const
{
	if ( IsCubeOrCubeArray() )
	{
		check( NumLayers == 1 );

		// bLongLatCubemap is sometimes set for LongLat Cube Arrays but not always
		if ( bLongLatCubemap )
		{
			return true;
		}
		else
		{
			// if NumSlices is not a multiple of 6, must be longlat !?
			return (NumSlices % 6) != 0;
		}
	}
	else
	{
		check( ! bLongLatCubemap );
		return false;
	}
}

// returns volume depth, or 1 if not a volume
int FTextureSource::GetVolumeSizeZ() const
{
	if ( IsVolume() )
	{
		check( NumLayers == 1 );
		return NumSlices;
	}
	else
	{
		return 1;
	}
}

static int GetFullMipCount(int32 SizeX,int32 SizeY,int32 SizeZ = 1)
{
	if ( SizeX == 0 || SizeY == 0 || SizeZ == 0 )
	{
		return 0;
	}
	
	int MaxDim = FMath::Max3(SizeX,SizeY,SizeZ);

	int32 MipCount = FMath::FloorLog2(MaxDim) + 1;

	return MipCount;
}

void FTextureSource::InitBlocked(const ETextureSourceFormat* InLayerFormats,
	const FTextureSourceBlock* InBlocks,
	int32 InNumLayers,
	int32 InNumBlocks,
	const uint8** InDataPerBlock)
{
	InitBlockedImpl(InLayerFormats, InBlocks, InNumLayers, InNumBlocks);

	int64 TotalBytes = CalcTotalSize();

	FUniqueBuffer Buffer = FUniqueBuffer::Alloc(TotalBytes);
	uint8* DataPtr = (uint8*)Buffer.GetData();

	if (InDataPerBlock)
	{
		for (int i = 0; i < InNumBlocks; ++i)
		{
			const int64 BlockSize = CalcBlockSize(InBlocks[i]);
			if (InDataPerBlock[i])
			{
				FMemory::Memcpy(DataPtr, InDataPerBlock[i], BlockSize);
			}
			else
			{
				memset(DataPtr,0,BlockSize);
			}
			DataPtr += BlockSize;
		}
	}

	UpdateChannelMinMaxFromIncomingTextureData(Buffer.GetView());
	BulkData.UpdatePayload(Buffer.MoveToShared(), Owner);

	// don't compress BulkData yet, it will be done by Compress() from PreSave()
	BulkData.SetCompressionOptions(UE::Serialization::ECompressionOptions::Disabled);
	UseHashAsGuid();
}

void FTextureSource::InitBlocked(const ETextureSourceFormat* InLayerFormats,
	const FTextureSourceBlock* InBlocks,
	int32 InNumLayers,
	int32 InNumBlocks,
	UE::Serialization::FEditorBulkData::FSharedBufferWithID NewData)
{
	InitBlockedImpl(InLayerFormats, InBlocks, InNumLayers, InNumBlocks);

	UpdateChannelMinMaxFromIncomingTextureData(NewData.GetPayload().GetView());
	BulkData.UpdatePayload(MoveTemp(NewData), Owner);

	// don't compress BulkData yet, it will be done by Compress() from PreSave()
	BulkData.SetCompressionOptions(UE::Serialization::ECompressionOptions::Disabled);
	UseHashAsGuid();
}

void FTextureSource::InitLayered(
	int32 NewSizeX,
	int32 NewSizeY,
	int32 NewNumSlices,
	int32 NewNumLayers,
	int32 NewNumMips,
	const ETextureSourceFormat* NewLayerFormat,
	const uint8* NewData)
{
	InitLayeredImpl(
		NewSizeX,
		NewSizeY,
		NewNumSlices,
		NewNumLayers,
		NewNumMips,
		NewLayerFormat
		);

	// beware: IsValid() is still false now because BulkData is not yet set up
	//	CalcLayerSize must not check IsValid()

	int64 TotalBytes = 0;
	for (int i = 0; i < NewNumLayers; ++i)
	{
		TotalBytes += CalcLayerSize(0, i);
	}
	
	// Init with NewData == null is used to allocate space, which is then filled with LockMip
	if (NewData != nullptr)
	{
		UpdateChannelMinMaxFromIncomingTextureData(FMemoryView(NewData, TotalBytes));
		BulkData.UpdatePayload(FSharedBuffer::Clone(NewData, TotalBytes), Owner);
	}
	else
	{
		// make sure data is initialized to zero:
		FUniqueBuffer Buffer = FUniqueBuffer::AllocZeroed(TotalBytes);
		BulkData.UpdatePayload(Buffer.MoveToShared(), Owner);
	}
	
	// don't compress BulkData yet, it will be done by Compress() from PreSave()
	BulkData.SetCompressionOptions(UE::Serialization::ECompressionOptions::Disabled);
	UseHashAsGuid();
}

void FTextureSource::InitLayered(
	int32 NewSizeX,
	int32 NewSizeY,
	int32 NewNumSlices,
	int32 NewNumLayers,
	int32 NewNumMips,
	const ETextureSourceFormat* NewLayerFormat,
	UE::Serialization::FEditorBulkData::FSharedBufferWithID NewData)
{
	InitLayeredImpl(
		NewSizeX,
		NewSizeY,
		NewNumSlices,
		NewNumLayers,
		NewNumMips,
		NewLayerFormat
	);

	UpdateChannelMinMaxFromIncomingTextureData(NewData.GetPayload().GetView());
	BulkData.UpdatePayload(MoveTemp(NewData), Owner);

	// don't compress BulkData yet, it will be done by Compress() from PreSave()
	BulkData.SetCompressionOptions(UE::Serialization::ECompressionOptions::Disabled);
	UseHashAsGuid();
}

void FTextureSource::Init(
		int32 NewSizeX,
		int32 NewSizeY,
		int32 NewNumSlices,
		int32 NewNumMips,
		ETextureSourceFormat NewFormat,
		const uint8* NewData
		)
{
	InitLayered(NewSizeX, NewSizeY, NewNumSlices, 1, NewNumMips, &NewFormat, NewData);
}

void FTextureSource::Init(const FImageView & Image)
{
	ETextureSourceFormat SourceFormat = FImageCoreUtils::ConvertToTextureSourceFormat(Image.Format);

	// FImageView has gamma information too that is lost
	// TextureSource does not store gamma information (it's in the owning Texture)
	// this function does NOT set Texture->SRGB , you must do so!

	Init(Image.SizeX,Image.SizeY,Image.NumSlices,1,SourceFormat,(const uint8 *)Image.RawData);
}

void FTextureSource::Init(
	int32 NewSizeX,
	int32 NewSizeY,
	int32 NewNumSlices,
	int32 NewNumMips,
	ETextureSourceFormat NewFormat,
	UE::Serialization::FEditorBulkData::FSharedBufferWithID NewData
)
{
	InitLayered(NewSizeX, NewSizeY, NewNumSlices, 1, NewNumMips, &NewFormat, MoveTemp(NewData));
}

void FTextureSource::Init2DWithMipChain(
	int32 NewSizeX,
	int32 NewSizeY,
	ETextureSourceFormat NewFormat
	)
{
	int32 NewMipCount = GetFullMipCount(NewSizeX,NewSizeY);
	Init(NewSizeX, NewSizeY, 1, NewMipCount, NewFormat);
}

void FTextureSource::InitLayered2DWithMipChain(
	int32 NewSizeX,
	int32 NewSizeY,
	int32 NewNumLayers,
	const ETextureSourceFormat* NewFormat)
{
	int32 NewMipCount = GetFullMipCount(NewSizeX,NewSizeY);
	InitLayered(NewSizeX, NewSizeY, 1, NewNumLayers, NewMipCount, NewFormat);
}

void FTextureSource::InitCubeWithMipChain(
	int32 NewSizeX,
	int32 NewSizeY,
	ETextureSourceFormat NewFormat
	)
{
	int32 NewMipCount = GetFullMipCount(NewSizeX,NewSizeY);
	Init(NewSizeX, NewSizeY, 6, NewMipCount, NewFormat);
}

void FTextureSource::InitWithCompressedSourceData(
	int32 NewSizeX,
	int32 NewSizeY,
	int32 NewNumMips,
	ETextureSourceFormat NewFormat,
	const TArrayView64<uint8> NewData,
	ETextureSourceCompressionFormat NewSourceFormat
)
{
	const int32 NewNumSlice = 1;
	const int32 NewNumLayer = 1;
	InitLayeredImpl(
		NewSizeX,
		NewSizeY,
		NewNumSlice,
		NewNumLayer,
		NewNumMips,
		&NewFormat
		);

	CompressionFormat = NewSourceFormat;

	if ( NewSourceFormat == TSCF_None )
	{
		UpdateChannelMinMaxFromIncomingTextureData(MakeMemoryView(NewData));
	}
	BulkData.UpdatePayload(FSharedBuffer::Clone(NewData.GetData(), NewData.Num()), Owner);

	// don't compress BulkData yet, it will be done by Compress() from PreSave()
	BulkData.SetCompressionOptions(UE::Serialization::ECompressionOptions::Disabled);	
	UseHashAsGuid();
}

void FTextureSource::InitWithCompressedSourceData(
	int32 NewSizeX,
	int32 NewSizeY,
	int32 NewNumMips,
	ETextureSourceFormat NewFormat,
	UE::Serialization::FEditorBulkData::FSharedBufferWithID NewSourceData,
	ETextureSourceCompressionFormat NewSourceFormat
)
{
	const int32 NewNumSlice = 1;
	const int32 NewNumLayer = 1;
	InitLayeredImpl(
		NewSizeX,
		NewSizeY,
		NewNumSlice,
		NewNumLayer,
		NewNumMips,
		&NewFormat
	);

	CompressionFormat = NewSourceFormat;
	
	if ( NewSourceFormat == TSCF_None )
	{
		UpdateChannelMinMaxFromIncomingTextureData(NewSourceData.GetPayload().GetView());
	}
	BulkData.UpdatePayload(MoveTemp(NewSourceData), Owner);

	// don't compress BulkData yet, it will be done by Compress() from PreSave()
	BulkData.SetCompressionOptions(UE::Serialization::ECompressionOptions::Disabled);	
	UseHashAsGuid();
}

FTextureSource FTextureSource::CopyTornOff() const
{
#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&const_cast<FCriticalSection &>(BulkDataLock.Get()));
#endif

	FTextureSource Result;
	// Set the Torn off flag on Result.BulkData so that the copy constructor below will not set it
	Result.BulkData.TearOff();
	// Use the default copy constructor to copy all the fields without having to write them manually
	Result = *this;
	Result.Owner = nullptr; // TornOffs don't count as belonging to the same owner
	// Result can't talk to Owner any more, so save info we need :
	check( Owner != nullptr );
	check( &(Owner->GetPartial<FTextureBuildData>().Source) == this );

	Result.TornOffGammaSpace.SetNumZeroed(NumLayers);
	for (int32 LayerIndex = 0; LayerIndex < NumLayers; LayerIndex++)
	{
		// Make sure we save the gamma space for each layer, as well as with any format adjustments from our GetGammaSpace().
		Result.TornOffGammaSpace[LayerIndex] = this->GetGammaSpace(LayerIndex);
	}
	Result.TornOffTextureClass = Owner->GetTextureClass();
	Result.TornOffOwnerName = Owner->GetName();

	return Result;
}

static bool ShouldUseUEDeltaForFormat(ETextureSourceFormat Format)
{
	// should have been detected earlier in Source.IsValid() check :
	check( Format != TSF_Invalid && Format != TSF_MAX );

	if ( Format == TSF_RGBA16F || Format == TSF_RGBA32F ||
		Format == TSF_R16F || Format == TSF_R32F )
	{
		// float formats work fine in UEDelta , but there just isn't much benefit, so don't bother
		return false;
	}
	else
	{
		// note BGRE8 : yes!
		return true;
	}
}

void FTextureSource::RemoveCompression()
{
#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&BulkDataLock.Get());
#endif

	if ( CompressionFormat != TSCF_None )
	{
		// change to TSCF_None

		FSharedBuffer Buffer = Decompress();
		
		if ( ! HasLayerColorInfo() )
		{
			// since we're changing compression, go ahead and also update channel minmax now if not done
			UpdateChannelMinMaxFromIncomingTextureData(Buffer.GetView());
		}
		
		// BulkData.UpdatePayload does a slow hash update
		BulkData.UpdatePayload(Buffer, Owner);

		CompressionFormat = TSCF_None;
	}

	// BulkData LZ options not changed here
	
	// update the Id from the decompressed data :
	UseHashAsGuid();
}

void FTextureSource::Compress()
{
#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&BulkDataLock.Get());
#endif

	CheckTextureIsUnlocked(TEXT("Compress"));
	
	// !IsValid for size zero textures
	if ( !IsValid() || CompressionFormat == TSCF_JPEG || CompressionFormat == TSCF_UEJPEG )
	{
		// leave JPEG data alone, and no need to apply LZ on top of it
		BulkData.SetCompressionOptions(UE::Serialization::ECompressionOptions::Disabled);
		return;
	}

	// may already have "CompressionFormat" set (eg. to PNG)

	if ( ShouldUseUEDeltaForFormat(Format) )
	{
		if ( CompressionFormat != TSCF_UEDELTA )
		{
			// change to TSCF_UEDELTA

			// RemoveCompression will update the hash Id from the decompressed data :
			//	(unfortunately this is slow because the BulkData hash is slow and synchronous)
			RemoveCompression();

			check( CompressionFormat == TSCF_None );
			//FGuid IdBefore = GetId();

			FSharedBuffer Buffer = BulkData.GetPayload().Get();
		
			if ( ! HasLayerColorInfo() )
			{
				// since we're changing compression, go ahead and also update channel minmax now if not done
				UpdateChannelMinMaxFromIncomingTextureData(Buffer.GetView());
			}

			FSharedBuffer DeltaBuffer = DoUEDeltaTransform(Buffer,true);
			
			Buffer.Reset(); // release ref

			// note: at this moment it would be easy to try LZ compression on the delta and non-delta data and choose the best
			// if you care about small uasset size and don't mind a slightly slower encode
			//  (90% of uasset save time is not in this function)

			// BulkData.UpdatePayload does a slow hash update
			BulkData.UpdatePayload(DeltaBuffer, Owner);
			CompressionFormat = TSCF_UEDELTA;
			
			//	we try to keep "Id" == to the hash of the BulkData when it was the raw data
			//	the invariant ( Id == UE::Serialization::IoHashToGuid(BulkData.GetPayloadId()) )
			//	is no longer true after this, because we change the BulkData but keep the old Id
			//FGuid IdAfter = GetId();
			//check( IdAfter == IdBefore );
		}
	}
	else // not ShouldUseUEDeltaForFormat
	{
		RemoveCompression();
	}
		
	BulkData.SetCompressionOptions(ECompressedBufferCompressor::Kraken,ECompressedBufferCompressionLevel::Fast);
}

FSharedBuffer FTextureSource::Decompress(IImageWrapperModule* ) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSource::Decompress);

#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&const_cast<FCriticalSection &>(BulkDataLock.Get()));
#endif

	// ImageWrapperModule argument ignored, not drilled through DecompressImage

	FSharedBuffer Buffer;

	if ( !IsValid() )
	{
		// size zero texture
		return Buffer;
	}

	if (CompressionFormat != TSCF_None )
	{
		Buffer = TryDecompressData();
	}
	else
	{
		Buffer = BulkData.GetPayload().Get();
	}
	
	// note: you could now do BulkData.UnloadData() , but it currently does not actually cache decompressed data
	//	so that is usually a nop

	int64 ExpectedTotalSize = CalcTotalSize();

	// validate the size of the FSharedBuffer
	if ( Buffer.GetSize() != ExpectedTotalSize )
	{
		UE_LOGF(LogTexture,Warning,"Decompressed buffer does not match expected size : %lld != %lld",
			Buffer.GetSize(),ExpectedTotalSize);
	}

	return Buffer;
}

void FTextureSource::CheckTextureIsUnlocked(const TCHAR* DebugMessage)
{
	//note: BulkDataLock should be held before calling this

	// Asserts if a FTextureSource is locked for read or write access, along with additional debug data
	checkf(LockState == ELockState::None, TEXT("%s cannot be called when FTextureSource is locked for %s access [%s]"), 
		DebugMessage,
		LexToString(LockState),
		Owner ? *Owner->GetFullName() : *TornOffOwnerName);	
}

// constructor locks the mip (can fail, pointer will be null)
FTextureSource::FMipLock::FMipLock(ELockState InLockState,FTextureSource * InTextureSource,int32 InBlockIndex, int32 InLayerIndex, int32 InMipIndex)
:
	LockState(InLockState),
	TextureSource(InTextureSource),
	BlockIndex(InBlockIndex),
	LayerIndex(InLayerIndex),
	MipIndex(InMipIndex)
{
	FMutableMemoryView Locked = TextureSource->LockMipInternal(BlockIndex, LayerIndex, MipIndex, LockState, Image);
	if ( Locked.IsEmpty() )
	{
		Image = FImageView();
		LockState = ELockState::None;
		check( !IsValid() );
	}
	else
	{
		Image.RawData = (uint8*)Locked.GetData();
		check( IsValid() );
	}
}

FTextureSource::FMipLock::FMipLock(ELockState InLockState,FTextureSource * InTextureSource,int32 InMipIndex) :
	FMipLock(InLockState,InTextureSource,0,0,InMipIndex)
{
}

// move constructor :
FTextureSource::FMipLock::FMipLock(FMipLock&& RHS) :
	LockState(RHS.LockState),
	TextureSource(RHS.TextureSource),
	BlockIndex(RHS.BlockIndex),
	LayerIndex(RHS.LayerIndex),
	MipIndex(RHS.MipIndex),
	Image(RHS.Image)
{
	// blank out RHS so it doesn't try to unlock :
	RHS.LockState = ELockState::None;
	RHS.Image = FImageView();
	check( ! RHS.IsValid() );
}

FTextureSource::FMipLock::~FMipLock()
{
	if ( IsValid() )
	{
		TextureSource->UnlockMip(BlockIndex,LayerIndex,MipIndex);
		LockState = ELockState::None;
		Image.RawData = nullptr;
	}
}

const uint8* FTextureSource::LockMipReadOnly(int32 BlockIndex, int32 LayerIndex, int32 MipIndex)
{
	FImageInfo Info;
	FMutableMemoryView View = LockMipInternal(BlockIndex, LayerIndex, MipIndex, ELockState::ReadOnly, Info);
	return (const uint8*) View.GetData();
}

uint8* FTextureSource::LockMip(int32 BlockIndex, int32 LayerIndex, int32 MipIndex)
{
	FImageInfo Info;
	FMutableMemoryView View = LockMipInternal(BlockIndex, LayerIndex, MipIndex, ELockState::ReadWrite, Info);
	return (uint8*) View.GetData();
}

FMutableMemoryView FTextureSource::LockMipInternal(int32 BlockIndex, int32 LayerIndex, int32 MipIndex, ELockState RequestedLockState, FImageInfo & OutImageInfo)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSource::LockMip);
	
#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&BulkDataLock.Get());
	// BulkDataLock protects LockState, NumLockedMips
	// note that it does NOT actually protect the bits of the texture data
	// that is, it's released when we leave this function, so it is not held during LockMip to UnlockMip
	// that means multiple threads can have locked mips and act on them at the same time
	// it only protects the lock accounting variables
#endif

	checkf(RequestedLockState != ELockState::None, TEXT("Cannot call FTextureSource::LockMipInternal with a RequestedLockState of type ELockState::None"));

	// This "lock" is not a critical section; it does not block multi-threaded access
	//  rather it is a way to scope access to the decompressed mip data
	// it does work for multi-threaded reads, but NOT for multi-threaded writes
	//
	// this is a sort of RW lock, not really.  eg. if you try to lock for write when previously locked for read,
	//	it does not block on the read locks being released the way a RW lock would
	// this lock is recursive (can have multiple locks from the same thread)
	// we do allow locking for read inside a lock write on the same thread, but not vice-versa (can not lock for write from inside a read lock)
	// locking for write from multiple threads is *allowed* by this code, which is wrong of course
	//	this all works only if the rules of texture threading are followed
	// that is :
	//	1. only the main thread should mutate textures
	//	2. before mutating textures, always use PreEditChange/PostEditChange, this blocks any async builds
	//	3. the only multi-threaded access of textures should be for *read* (eg. the builder can run on tasks, but only reads textures)
	//	4. writing should always be single threaded and no multi-threaded reads can happen while one thread is writing
	//
	// so things you would normally expect a RW lock to protect against are not allowed to happen by the texture threading rules
	//  and this RW lock does not enforce them or provide protection!
	//
	// note: actually locks the whole texture, not one mip at a time
	//
	// note: if you are using this to access mips one at a time, that is very inefficient unless you hold one lock ref throughout

	if ( ! GetMipImageInfo(OutImageInfo,BlockIndex,LayerIndex,MipIndex) )
	{
		// failed, did not get lock, do not call Unlock
		return FMutableMemoryView();
	}
	
	if (NumLockedMips > 0 && RequestedLockState != LockState)
	{
		// previously locked, and requested lock is not the same as previous
		if ( LockState == ELockState::ReadWrite )
		{
			// previous lock was for write
			// we're requesting a read
			//	allow it, promote our request to write
			// this must be happening due to recursive locking, NOT from different threads
			// if anyone has a write lock, texture multi-threading is not allowed
			RequestedLockState = ELockState::ReadWrite;
		}
		else
		{
			// was previously locked for read, now wants to write
			// that is not allowed, will fail
			check( LockState == ELockState::ReadOnly );
			check( RequestedLockState == ELockState::ReadWrite );

			UE_LOGF(LogTexture,Error, "LockMip cannot lock for write when previously locked for read [%ls]", 
				Owner ? *Owner->GetFullName() : *TornOffOwnerName);	
				
			// no data, you did not get the lock, do not call Unlock
			return FMutableMemoryView();
		}
	}

	if (LockedMipData.IsNull())
	{
		checkf(NumLockedMips == 0, TEXT("Texture mips are locked but the LockedMipData is missing"));
		LockedMipData = Decompress(nullptr);
	}
	
	FMutableMemoryView MipView;

	if (RequestedLockState == ELockState::ReadOnly)
	{
		// We cast away the const as the ReadOnly wrapper will put it back.
		FSharedBuffer ReadOnlyMip = LockedMipData.GetDataReadOnly();
		MipView = FMutableMemoryView((void*)ReadOnlyMip.GetData(), ReadOnlyMip.GetSize());
	}
	else
	{
		MipView = LockedMipData.GetDataReadWriteView();
	}

	if ( MipView.IsEmpty() )
	{
		// no data, you did not get the lock, do not call Unlock
		return FMutableMemoryView();
	}
		
	int64 MipOffset = CalcMipOffset(BlockIndex, LayerIndex, MipIndex);
	int64 MipSize = OutImageInfo.GetImageSizeBytes();

	MipView.MidInline(MipOffset, MipSize);
	if (MipView.GetSize() != MipSize)
	{
		UE_LOGF(LogTexture,Error,"Mip Data is too small : %lld < %lld+%lld", LockedMipData.GetSize(),MipOffset,MipSize); 
		LockedMipData.Reset();
		return FMutableMemoryView();
	}

	if (NumLockedMips == 0)
	{
		LockState = RequestedLockState;
	}
	else
	{
		checkf(LockState == RequestedLockState, TEXT("Cannot change the lock type until UnlockMip is called"));
	}

	++NumLockedMips;

	return MipView;
}

void FTextureSource::UnlockMip(int32 BlockIndex, int32 LayerIndex, int32 MipIndex)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSource::UnlockMip);
	
#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&BulkDataLock.Get());
#endif

	check(BlockIndex < GetNumBlocks());
	check(LayerIndex < NumLayers);
	check(MipIndex < MAX_TEXTURE_MIP_COUNT);
	check(NumLockedMips > 0u);
	check(LockState != ELockState::None);

	// if we are the last unlock then run color analysis on the mip data if it's changed.
	if (LockState == ELockState::ReadWrite &&
		NumLockedMips == 1)
	{
		UpdateChannelLinearMinMax();
	}

	--NumLockedMips;
	if (NumLockedMips == 0u)
	{
		// If the lock was for Read/Write then we need to assume that the decompressed copy
		// we returned (LockedMipData) was updated and should update the payload accordingly.
		// This will wipe the compression format that we used to have.
		if (LockState == ELockState::ReadWrite)
		{
			UE_CLOGF(CompressionFormat == TSCF_JPEG, LogTexture, Warning, "Call to FTextureSource::UnlockMip will cause texture source to lose it's jpeg storage format");

			BulkData.UpdatePayload(LockedMipData.Release(), Owner);
			// don't compress BulkData yet, it will be done by Compress() from PreSave()
			BulkData.SetCompressionOptions(UE::Serialization::ECompressionOptions::Disabled);

			CompressionFormat = TSCF_None;

			// Need to unlock before calling UseHashAsGuid
			LockState = ELockState::None;
			UseHashAsGuid();
		}

		LockState = ELockState::None;
		LockedMipData.Reset();
	}
}

bool FTextureSource::GetMipImage(FImage & OutImage, int32 BlockIndex, int32 LayerIndex, int32 MipIndex)
{

	FMipLock MipLock(FTextureSource::ELockState::ReadOnly,this,BlockIndex,LayerIndex,MipIndex);

	if( ! MipLock.IsValid() )
	{
		return false;
	}

	// MipLock.Image points into the lock sharedbuffer
	//	allocate memory in destination and memcpy it out
	MipLock.Image.CopyTo(OutImage);

	return true;
}

bool FTextureSource::GetMipData(TArray64<uint8>& OutMipData, int32 BlockIndex, int32 LayerIndex, int32 MipIndex, IImageWrapperModule* )
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSource::GetMipData (TArray64));
	
	// note: do not use this to get all mips by calling GetMipData repeatedly, it's very inefficient, as it may decompress the source each time
	//	instead use the GetMipData that returns all mips in one call

	FImage MipImage;
	if ( ! GetMipImage(MipImage,BlockIndex,LayerIndex,MipIndex) )
	{
		return false;
	}

	OutMipData = MoveTemp(MipImage.RawData);

	check( OutMipData.Num() == MipImage.GetImageSizeBytes() );

	return true;
}

FTextureSource::FMipData FTextureSource::GetMipData(IImageWrapperModule* )
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSource::GetMipData (FMipData));

	if ( LockMipReadOnly(0,0,0) == nullptr )
	{
		// failed!
		UE_LOGF(LogTexture, Error, "LockMipReadOnly failed in GetMipData");

		return FMipData(*this,FSharedBuffer());
	}
	else
	{
		FSharedBuffer DecompressedData = LockedMipData.GetDataReadOnly();

		UnlockMip(0,0,0);

		return FMipData(*this, DecompressedData);
	}
}

bool FTextureSource::GetMipImageInfo(FImageInfo & OutImage, int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const
{
	if ( BlockIndex < 0 || BlockIndex >= GetNumBlocks() )
	{
		return false;
	}
	if ( LayerIndex < 0 || LayerIndex >= GetNumLayers() )
	{
		return false;
	}

	FTextureSourceBlock Block;
	GetBlock(BlockIndex,Block);

	if ( MipIndex < 0 || MipIndex >= Block.NumMips )
	{
		return false;
	}

	OutImage.SizeX = FMath::Max(Block.SizeX >> MipIndex, 1);
	OutImage.SizeY = FMath::Max(Block.SizeY >> MipIndex, 1);
	OutImage.NumSlices = GetMippedNumSlices(Block.NumSlices,MipIndex);
	OutImage.Format = FImageCoreUtils::ConvertToRawImageFormat(GetFormat(LayerIndex));
	OutImage.GammaSpace = GetGammaSpace(LayerIndex);

	return true;
}

int64 FTextureSource::CalcMipSize(int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const
{
	FImageInfo Image;
	if ( ! GetMipImageInfo(Image,BlockIndex,LayerIndex,MipIndex) )
	{
		return 0;
	}

	return Image.GetImageSizeBytes();
}

int64 FTextureSource::GetBytesPerPixel(int32 LayerIndex) const
{
	// note: if !IsValid() this will check() because Format will be PF_Invalid

	return GetBytesPerPixel(GetFormat(LayerIndex));
}

bool FTextureSource::IsBlockPowerOfTwo(int32 BlockIndex) const
{
	FTextureSourceBlock Block;
	GetBlock(BlockIndex, Block);
	return FMath::IsPowerOfTwo(Block.SizeX) && FMath::IsPowerOfTwo(Block.SizeY);
}

bool FTextureSource::AreAllBlocksPowerOfTwo() const
{
	int32 NumBlocks = GetNumBlocks();
	for(int32 BlockIndex=0;BlockIndex<NumBlocks;BlockIndex++)
	{
		if ( ! IsBlockPowerOfTwo(BlockIndex) )
		{
			return false;
		}
	}
	return true;
}

bool FTextureSource::IsValid() const
{
	// note: the check of HasPayloadData() means that during Init() we are not yet IsValid() until the BulkData is set
	// a zero size TextureSource is considered not valid

	return SizeX > 0 && SizeY > 0 && NumSlices > 0 && NumLayers > 0 && NumMips > 0 &&
		Format != TSF_Invalid && HasPayloadData();
}

void FTextureSource::GetBlock(int32 Index, FTextureSourceBlock& OutBlock) const
{
	check(Index < GetNumBlocks());
	if (Index == 0)
	{
		OutBlock.BlockX = BaseBlockX;
		OutBlock.BlockY = BaseBlockY;
		OutBlock.SizeX = SizeX;
		OutBlock.SizeY = SizeY;
		OutBlock.NumSlices = NumSlices;
		OutBlock.NumMips = NumMips;
	}
	else
	{
		OutBlock = Blocks[Index - 1];
	}
}

FIntPoint FTextureSource::GetLogicalSize() const
{
	const int32 NumBlocks = GetNumBlocks();
	int32 SizeInBlocksX = 0;
	int32 SizeInBlocksY = 0;
	int32 BlockSizeX = 0;
	int32 BlockSizeY = 0;
	for (int32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
	{
		FTextureSourceBlock SourceBlock;
		GetBlock(BlockIndex, SourceBlock);
		SizeInBlocksX = FMath::Max(SizeInBlocksX, SourceBlock.BlockX + 1);
		SizeInBlocksY = FMath::Max(SizeInBlocksY, SourceBlock.BlockY + 1);
		BlockSizeX = FMath::Max(BlockSizeX, SourceBlock.SizeX);
		BlockSizeY = FMath::Max(BlockSizeY, SourceBlock.SizeY);
	}
	return FIntPoint(SizeInBlocksX * BlockSizeX, SizeInBlocksY * BlockSizeY);
}

FIntPoint FTextureSource::GetSizeInBlocks() const
{
	const int32 NumBlocks = GetNumBlocks();
	int32 SizeInBlocksX = 0;
	int32 SizeInBlocksY = 0;
	for (int32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
	{
		FTextureSourceBlock SourceBlock;
		GetBlock(BlockIndex, SourceBlock);
		SizeInBlocksX = FMath::Max(SizeInBlocksX, SourceBlock.BlockX + 1);
		SizeInBlocksY = FMath::Max(SizeInBlocksY, SourceBlock.BlockY + 1);
	}
	return FIntPoint(SizeInBlocksX, SizeInBlocksY);
}

FString FTextureSource::GetIdString() const
{
	FString GuidString = GetId().ToString();
	if (bGuidIsHash)
	{
		GuidString += TEXT("X");
	}
	return GuidString;
}

int FTextureSource::GetMippedNumSlices(int InNumSlices,int InMipIndex) const
{
	// old behavior was to not mip down NumSlices in TextureSource for volume SizeZ
	//return InNumSlices;

	// what to do with NumSlices on the mip ?
	// if this is an Array, it should stay the same
	// if this is a Volume, it should mip down

	// TextureSource does not know if it's a volume or not
	// need to check type of Owner Texture

	check( InNumSlices > 0 );
	// fast path short cut : 1 slice is always 1 slice
	if ( InNumSlices == 1 )
	{
		return 1;
	}

	if ( IsVolume() )
	{
		return FMath::Max(InNumSlices >> InMipIndex, 1);
	}
	else
	{
		return InNumSlices;
	}	
}

ETextureClass FTextureSource::GetTextureClass() const
{
	// TextureSource does not know its own class, but its owning Texture does :
	if ( Owner != nullptr )
	{
		return Owner->GetTextureClass();
	}
	else
	{
		// torn off, should have saved TornOffTextureClass
		check( TornOffTextureClass != ETextureClass::Invalid );
		return TornOffTextureClass;
	}
}

// Texture->GetGammaSpace is the desired gamma space of the Platform texture we make
// TextureSource->GetGammaSpace is the way the source image pixels should be interpretted
EGammaSpace FTextureSource::GetGammaSpace(int LayerIndex) const
{
	// note: does not respect ETextureSourceEncoding EncodingOverride (but should)
	//	in most cases it is not possible to map EncodingOverride into our FImage GammaSpace
	//	even when EncodingOverride is Linear or sRGB it's often not possible, eg. if format is F32 we don't allow that to be SRGB
	//	in some cases it is possible; so we could return an EGammaSpace from EncodingOverride in those cases

	if ( ! ERawImageFormat::GetFormatNeedsGammaSpace( FImageCoreUtils::ConvertToRawImageFormat(GetFormat(LayerIndex)) ) )
	{
		return EGammaSpace::Linear;
	}

	// TextureSource does not know its own gamma, but its owning Texture does :
	if ( Owner != nullptr )
	{
		check( &(Owner->GetPartial<FTextureBuildData>().Source) == this );

		// same as Owner->GetGammaSpace , but uses LayerFormatSettings for SRGB flag
		FTextureFormatSettings FormatSettings;
		Owner->GetLayerFormatSettings(LayerIndex, FormatSettings);

		EGammaSpace GammaSpace = FormatSettings.SRGB ? ( Owner->GetPartial<FTextureBuildData>().bUseLegacyGamma ? EGammaSpace::Pow22 : EGammaSpace::sRGB ) : EGammaSpace::Linear;
		return GammaSpace;
	}
	else
	{
		// torn off, should have saved TornOffGammaSpace
		check(LayerIndex < TornOffGammaSpace.Num());
		if (LayerIndex >= TornOffGammaSpace.Num())
		{
			UE_LOGF(LogTexture, Error, "Torn off texture source doesn't have gamma copied!");
			return EGammaSpace::Linear;
		}

		check( TornOffGammaSpace[LayerIndex] != EGammaSpace::Invalid );
		return TornOffGammaSpace[LayerIndex];
	}
}

FString FTextureSource::GetSourceCompressionAsString() const
{
	return StaticEnum<ETextureSourceCompressionFormat>()->GetDisplayNameTextByValue(GetSourceCompression()).ToString();
}

int64 FTextureSource::GetTotalTopMipPixelCount() const
{
	int64 TotalPixels = 0;

	for(int64 BlockIndex=0;BlockIndex<GetNumBlocks();BlockIndex++)
	{
		FTextureSourceBlock Block;
		GetBlock(BlockIndex, Block);

		int64 BlockPixels = (int64) Block.SizeX * Block.SizeY * Block.NumSlices;

		TotalPixels += BlockPixels;
	}

	TotalPixels *= GetNumLayers();

	return TotalPixels;
}

FSharedBuffer FTextureSource::DoUEDeltaTransform(FSharedBuffer InBuffer,bool bForward) const
{
	int64 InBufferSize = InBuffer.GetSize();		
	int64 ImageSize = CalcTotalSize();
	
	if ( InBufferSize != ImageSize )
	{
		// this can be hit on corrupt uassets
		ensureMsgf( InBufferSize == ImageSize , 
			TEXT("DoUEDeltaTransform InBufferSize = %lld ImageSize = %lld mismatch ; likely corrupt asset."),
			InBufferSize, ImageSize
			);

		return FSharedBuffer();
	}

	if ( ImageSize == 0 )
	{
		return InBuffer;
	}
	
	TRACE_CPUPROFILER_EVENT_SCOPE(Texture.DoUEDelta);

	const uint8 * InData = (const uint8 *) InBuffer.GetData();

	// add all FImageViews to an array
	// large ones, cut here ; maybe also de-slice here (or that can be part of cutting big ones)
	//	(need a stride)
	// then ParallelFor over all of them
	// in the ParallelFor visit each row and call the row delta op
	//	put the row delta op in another file and SIMD it
	// limit row length to 8192 bytes so stays in L1 (cut in columns, hence need stride)

	TArray64<FImageViewStrided> ImageViewPortions;
	ImageViewPortions.Empty(16);

	for(int64 BlockIndex=0;BlockIndex<GetNumBlocks();BlockIndex++)
	{
		FTextureSourceBlock Block;
		GetBlock(BlockIndex, Block);

		for(int64 LayerIndex=0;LayerIndex<GetNumLayers();LayerIndex++)
		{
			for(int64 MipIndex=0;MipIndex<Block.NumMips;MipIndex++)
			{
				int64 MipOffset = CalcMipOffset(BlockIndex, LayerIndex, MipIndex);
				
				FImageView Image;
				verify( GetMipImageInfo(Image,BlockIndex,LayerIndex,MipIndex) );

				int64 MipSize = Image.GetImageSizeBytes();
				check( MipOffset+MipSize <= ImageSize );

				const uint8 * InPtr = InData + MipOffset;

				Image.RawData = (void *)InPtr;
				
				FImageCoreDelta::AddSplitStridedViewsForDelta( ImageViewPortions, Image);
			}
		}
	}
	
	// Out bytes are same size and layout as In bytes :
	TArray64<uint8> OutArray;
	OutArray.SetNumUninitialized(ImageSize);
	uint8 * OutData = &OutArray[0];
	
	// parallel on ImageViewPortions :
	
	ParallelFor(TEXT("Texture.DoUEDelta.PF"), ImageViewPortions.Num(), 1, [=](int64 JobIndex)
	{
		const FImageViewStrided & Part = ImageViewPortions[JobIndex];
		const uint8 * InPtr = (const uint8 *)Part.RawData;
		int64 InOffset = InPtr - InData;
		uint8 * OutPtr = OutData + InOffset;
		
		FImageCoreDelta::DoTransform(Part,OutPtr,bForward);
	}, EParallelForFlags::Unbalanced);

	return MakeSharedBufferFromArray(MoveTemp(OutArray));
}

FSharedBuffer FTextureSource::TryDecompressData() const
{
	// BulkDataLock should be held before calling this!

	check( CompressionFormat != TSCF_None );

	if ( CompressionFormat == TSCF_UEDELTA )
	{
		// get de-LZ'ed payload :
		FSharedBuffer Payload = BulkData.GetPayload().Get();

		FSharedBuffer RawBuffer = DoUEDeltaTransform(Payload,false);
				
		return RawBuffer;
	}
	else if (NumLayers == 1 && NumSlices == 1 && Blocks.Num() == 0)
	{
		// PNG or JPEG
		FSharedBuffer Payload = BulkData.GetPayload().Get();

		FImage Image;
		if ( ! FModuleManager::LoadModuleChecked<IImageWrapperModule>("ImageWrapper").DecompressImage(Payload.GetData(), Payload.GetSize(), Image) )
		{
			int64 LayerSize = CalcLayerSize(0,0);
			int64 PayloadSize = Payload.GetSize();
			
			UE_LOGF(LogTexture, Display, "TryDecompressData failed: LayerSize = %lld PayloadSize = %lld",LayerSize,PayloadSize);
			UE_LOGF(LogTexture, Display, "TryDecompressData failed: LoadedMainStreamObjectVersion = %d, TextureSourceVirtualization = %d, VolumetricCloudReflectionSampleCountDefaultUpdate = %d",
				Owner ? Owner->GetPartial<FTextureBuildData>().LoadedMainStreamObjectVersion : 0,
				FUE5MainStreamObjectVersion::TextureSourceVirtualization,
				FUE5MainStreamObjectVersion::VolumetricCloudReflectionSampleCountDefaultUpdate);

			if ( LayerSize == PayloadSize )
			{
				// this is most likely from the bug where data is marked TSCF_PNG but is actually uncompressed
				// fix CompressionFormat for the future :
				checkf( CompressionFormat == TSCF_PNG ,
					TEXT("expected CompressionFormat PNG, got %d=%s on [%s]"), 
					(int)CompressionFormat,
					*GetSourceCompressionAsString(),
					Owner ? *Owner->GetFullName() : *TornOffOwnerName);
				const_cast<FTextureSource *>(this)->CompressionFormat = TSCF_None;

				UE_LOGF(LogTexture, Warning, "TryDecompressData data marked compressed appears to be uncompressed?");
				return Payload;
			}
			else
			{
				UE_LOGF(LogTexture, Error, "TryDecompressData failed to return uncompressed data");
				return FSharedBuffer();
			}
		}

		// we got data in Image.Format
		// we expect data in TSF "Format"
		ERawImageFormat::Type RawFormat = FImageCoreUtils::ConvertToRawImageFormat(Format);

		if ( Image.Format != RawFormat )
		{
			// this shouldn't ever happen currently
			UE_LOGF(LogTexture, Warning, "TryDecompressData unexpected format conversion?");

			Image.ChangeFormat(RawFormat, GetGammaSpace(0));
		}
			
		if ( CompressionFormat == TSCF_PNG && Format == TSF_BGRA8 )
		{
			// Legacy bug, must be matched in Compress & Decompress
			// see FTextureSource::Compress
			// TODO: TSF_BGRA8 is stored as RGBA, so the R and B channels are swapped in the internal png. Should we fix this?
			FImageCore::TransposeImageRGBABGRA(Image);
		}

		return MakeSharedBufferFromArray(MoveTemp(Image.RawData));
	}
	else
	{
		UE_LOGF(LogTexture, Warning, "Compressed source art is in an invalid format NumLayers:(%d) NumSlices:(%d) NumBlocks:(%d)",
			NumLayers, NumSlices, Blocks.Num());
		return FSharedBuffer();
	}	
}

static inline TCHAR NibToHexT(int nib)
{
	int ret = ( nib >= 10 ) ? ( TEXT('A')+nib-10 ) : ( TEXT('0')+nib );
	return (TCHAR)ret;
}

void FTextureSource::ExportCustomProperties(FOutputDevice& Out, uint32 Indent)
{
#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&const_cast<FCriticalSection &>(BulkDataLock.Get()));
#endif

	CheckTextureIsUnlocked(TEXT("ExportCustomProperties"));

	FSharedBuffer Payload = BulkData.GetPayload().Get();
	uint64 PayloadSize = Payload.GetSize();

	Out.Logf(TEXT("%sCustomProperties TextureSourceData "), FCString::Spc(Indent));

	Out.Logf(TEXT("PayloadSize=%llu "), PayloadSize);

	// beware puts PayloadSize*3 into a TCHAR string (actually PayloadSize*6 bytes)
	//	this can be larger than 2 GB (32 bit limit)
	
	//These are ignored:
	ELogVerbosity::Type LogVerbosity = ELogVerbosity::Log;
	FName LogCategory;

	TCHAR Scratch[4096];

	const uint8 * PayloadPtr = (const uint8*)Payload.GetData();
	const uint8 * PayloadEnd = PayloadPtr + PayloadSize;

	while( PayloadPtr < PayloadEnd )
	{
		uint64 PayloadRemaining = PayloadEnd - PayloadPtr;
		uint64 NumFitInScratch = ((sizeof(Scratch)/sizeof(Scratch[0])) - 1)/3;
		uint64 CurLen = FMath::Min<uint64>( PayloadRemaining, NumFitInScratch );
		
		TCHAR * ScratchPtr = Scratch;
		for(uint64 i=0;i<CurLen;i++)
		{
			uint8 b = *PayloadPtr++;
			*ScratchPtr++ = NibToHexT( b>>4 );
			*ScratchPtr++ = NibToHexT( b&0xF );
			*ScratchPtr++ = TEXT(' ');
		}
		*ScratchPtr++ = 0;
		
		Out.Serialize(Scratch,LogVerbosity,LogCategory);
	}
}

void FTextureSource::ImportCustomProperties(const TCHAR* SourceText, FFeedbackContext* Warn)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSource::ImportCustomProperties);

#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&const_cast<FCriticalSection &>(BulkDataLock.Get()));
#endif

	CheckTextureIsUnlocked(TEXT("ImportCustomProperties"));

	if (FParse::Command(&SourceText, TEXT("TextureSourceData")))
	{
		uint64 PayloadSize = 0;
		if (FParse::Value(SourceText, TEXT("PayloadSize="), PayloadSize))
		{
			while (*SourceText && (!FChar::IsWhitespace(*SourceText)))
			{
				++SourceText;
			}
			FParse::Next(&SourceText);
		}

		bool bSuccess = true;
		if (PayloadSize > (uint64)0)
		{
			FUniqueBuffer Buffer = FUniqueBuffer::Alloc(PayloadSize);
			uint8* DestData = (uint8*)Buffer.GetData();
			if (DestData)
			{
				uint64 NumTokensParsed = 0;
				uint64 Index = 0;
				while (FChar::IsHexDigit(*SourceText))
				{
					if (Index < PayloadSize)
					{
						uint8 Value = 0;
						// Don't use FCString::Strtoi as it can be pathologically slow on some platforms because of the StringCast conversion to convert from TCHAR to char. 
						while (FChar::IsHexDigit(*SourceText))
						{
							Value = (Value << 4) | TCharToNibble(*SourceText++);
						}
						DestData[Index++] = Value;
					}
					else
					{
						// If there are more hex tokens despite the Index having reached PayloadSize, then the input is malformed. We still want to advance the parsing in such to avoid looping infintely
						while (FChar::IsHexDigit(*SourceText))
						{
							++SourceText;
						}
					}
					++NumTokensParsed;
					FParse::Next(&SourceText);
				}

				if (NumTokensParsed != PayloadSize)
				{
					Warn->Log(*FText::Format(NSLOCTEXT("UnrealEd", "Importing_TextureSource_SyntaxError", "Syntax Error : num tokens: {0} vs. payload size: {1}"), { NumTokensParsed, PayloadSize}).ToString());
					bSuccess = false;
				}
			}
			else
			{
				Warn->Log(*NSLOCTEXT("UnrealEd", "Importing_TextureSource_BulkDataAllocFailure", "Couldn't allocate bulk data").ToString());
				bSuccess = false;
			}
			
			if (bSuccess)
			{
				// Data changed - we don't know the bounds anymore.
				// This seems very suspicious - expected data size doesn't seem to be checked at all? When is this used? Is then input data
				// compressed? If its uncompressed then we can run the color analysis on it..?
				ResetLayerColorInfo();

				BulkData.UpdatePayload(Buffer.MoveToShared(), Owner);
			}
		}

		if (bSuccess)
		{
			if (!bGuidIsHash)
			{
				ForceGenerateGuid();
			}
		}
		else
		{
			BulkData.Reset();
		}
	}
	else
	{
		Warn->Log(*NSLOCTEXT("UnrealEd", "Importing_TextureSource_MissingTextureSourceDataCommand", "Missing TextureSourceData tag from import text.").ToString());
	}
}

void FTextureSource::ForceGenerateGuid()
{
	Id = FGuid::NewGuid();
	bGuidIsHash = false;
}

void FTextureSource::Reset()
{
#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&BulkDataLock.Get());
#endif

	check( LockState == ELockState::None && NumLockedMips == 0 );
	
	// Owner not Reset

	// TornOff members not reset ?

	BaseBlockX = 0;
	BaseBlockY = 0;
	SizeX = 0;
	SizeY = 0;
	NumSlices = 0;
	NumLayers = 0;
	NumMips = 0;
	Format = TSF_Invalid;
	LayerFormat.Empty();
	Blocks.Empty();
	BlockDataOffsets.Empty();
	bPNGCompressed_DEPRECATED = false;
	bLongLatCubemap = false;
	CompressionFormat = TSCF_None;
	LockedMipData.Reset();
	NumLockedMips = 0u;
	LockState = ELockState::None;
	
	ResetLayerColorInfo();

	BulkData.Reset();

	ForceGenerateGuid(); // sets Id and bGuidIsHash
}

// total size in bytes including all blocks and layers
int64 FTextureSource::CalcTotalSize() const
{
	if ( SizeX == 0 || SizeY == 0 || NumSlices == 0 || NumLayers == 0 || NumMips == 0 || Format == TSF_Invalid )
	{
		// size zero texture
		return 0;
	}

	int NumBlocks = GetNumBlocks();
	int64 TotalBytes = 0;
	for (int i = 0; i < NumBlocks; ++i)
	{
		TotalBytes += CalcBlockSize(i);
	}
	return TotalBytes;
}

int64 FTextureSource::CalcBlockSize(int32 BlockIndex) const
{
	FTextureSourceBlock Block;
	GetBlock(BlockIndex, Block);
	return CalcBlockSize(Block);
}

int64 FTextureSource::CalcLayerSize(int32 BlockIndex, int32 LayerIndex) const
{
	FTextureSourceBlock Block;
	GetBlock(BlockIndex, Block);
	return CalcLayerSize(Block, LayerIndex);
}

int64 FTextureSource::CalcBlockSize(const FTextureSourceBlock& Block) const
{
	int64 TotalSize = 0;
	for (int32 LayerIndex = 0; LayerIndex < GetNumLayers(); ++LayerIndex)
	{
		TotalSize += CalcLayerSize(Block, LayerIndex);
	}
	return TotalSize;
}

int64 FTextureSource::CalcLayerSize(const FTextureSourceBlock& Block, int32 LayerIndex) const
{
	if ( SizeX == 0 || SizeY == 0 || NumSlices == 0 || NumLayers == 0 || NumMips == 0 || Format == TSF_Invalid )
	{
		// size zero texture
		return 0;
	}

	int64 BytesPerPixel = GetBytesPerPixel(LayerIndex);

	// This is used for memory allocation, so use FGuardedInt64 to rigorously check against overflow issues.
	FGuardedInt64 TotalSize(0);
	for (int32 MipIndex = 0; MipIndex < Block.NumMips; ++MipIndex)
	{
		// == CalcMipSize
		int32 MipSizeX = FMath::Max<int32>(Block.SizeX >> MipIndex, 1);
		int32 MipSizeY = FMath::Max<int32>(Block.SizeY >> MipIndex, 1);
		int32 MipSizeZ = GetMippedNumSlices(Block.NumSlices,MipIndex);

		TotalSize += FGuardedInt64(MipSizeX) * MipSizeY * MipSizeZ * BytesPerPixel;
	}

	checkf(TotalSize.IsValid(), TEXT("Invalid (overflowing) mip sizes made it in to FTextureSource::CalcLayerSize! Check import locations for mip size validation"));
	return TotalSize.Get(0);
}

int64 FTextureSource::CalcMipOffset(int32 BlockIndex, int32 LayerIndex, int32 OffsetToMipIndex) const
{
	if ( LayerIndex == 0 && OffsetToMipIndex == 0 )
	{
		// early out common case
		return BlockDataOffsets[BlockIndex];
	}

	/*************

	Memory layout :

	[Block 0            ][Block 1       ]
	[[layer     ][layer]][[layer][layer]]
	[[[mip][mip]][[mip]]][...

	Block start positions are cached in BlockDataOffsets[]
	then you step over whole layers
	then step into all mips on a layer

	note these are the mips in the *source*, not the number of mips generated

	note: BlockDataOffsets[] are not sorted, and BlockDataOffsets[0] == 0 is not guaranteed

	*************/

	check( BlockIndex < GetNumBlocks() );
	check( LayerIndex < GetNumLayers() );

	FTextureSourceBlock Block;
	GetBlock(BlockIndex, Block);
	check(OffsetToMipIndex < Block.NumMips);

	// This is used for memory indexing, so use FGuardedInt64 to rigorously check against overflow issues.
	FGuardedInt64 MipOffset(BlockDataOffsets[BlockIndex]);

	// Skip over the initial layers within the tile
	for (int i = 0; i < LayerIndex; ++i)
	{
		MipOffset += CalcLayerSize(Block, i);
	}

	int64 BytesPerPixel = GetBytesPerPixel(LayerIndex);

	for (int32 MipIndex = 0; MipIndex < OffsetToMipIndex; ++MipIndex)
	{
		// == CalcMipSize
		int32 MipSizeX = FMath::Max<int32>(Block.SizeX >> MipIndex, 1);
		int32 MipSizeY = FMath::Max<int32>(Block.SizeY >> MipIndex, 1);
		int32 MipSizeZ = GetMippedNumSlices(Block.NumSlices,MipIndex);

		MipOffset += FGuardedInt64(MipSizeX) * MipSizeY * MipSizeZ * BytesPerPixel;
	}

	checkf(MipOffset.IsValid(), TEXT("Invalid (overflowing) mip sizes made it in to FTextureSource::CalcMipOffset! Check import locations for mip size validation"));
	return MipOffset.Get(0);
}

// UseHashAsGuid is done automatically in UnlockMip, should not usually be called directly
//	calling it multiple times does not re-hash the data; it's harmless
void FTextureSource::UseHashAsGuid()
{
#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&const_cast<FCriticalSection &>(BulkDataLock.Get()));
#endif

	if ( bGuidIsHash && CompressionFormat == TSCF_UEDELTA )
	{
		// we try to keep Id == the hash of the TSCF_None data before Compress()
		// when the data is changed to UEDELTA , the hash is captured at that point
		// if you call UseHashAsGuid again after that, we do not change Id
		return;
	}

	// HasPayloadData is the same as Payload Size != 0
	if (HasPayloadData())
	{
		CheckTextureIsUnlocked(TEXT("UseHashAsGuid"));

		bGuidIsHash = true;
		Id = UE::Serialization::IoHashToGuid(BulkData.GetPayloadId());
	}
	else
	{
		// or ForceGenerateGuid() here?

		bGuidIsHash = true;
		Id.Invalidate();
	}
}

template <typename ArrayType>
static SIZE_T ArraySizeBytes(const ArrayType & Array)
{
	return (SIZE_T)( Array.Num() * Array.GetTypeSize() );
}

FGuid FTextureSource::GetId() const
{
	if (!bGuidIsHash)
	{
		return Id;
	}
	
	UE::DerivedData::FBuildVersionBuilder IdBuilder;
	IdBuilder << BaseBlockX;
	IdBuilder << BaseBlockY;
	IdBuilder << SizeX;
	IdBuilder << SizeY;	
	IdBuilder << NumSlices;
	IdBuilder << NumMips;
	IdBuilder << NumLayers;	
	IdBuilder << bLongLatCubemap;

	// GetId() result should not change when CompressionFormat changes
	//	so that before and after calling Compress() (save) , GetId() doesn't change
	TEnumAsByte<enum ETextureSourceCompressionFormat> CompressionFormatForIdBuilder = CompressionFormat;
	if ( CompressionFormat == TSCF_UEDELTA )
	{
		CompressionFormatForIdBuilder = TSCF_None;
	}

	IdBuilder << CompressionFormatForIdBuilder;
	IdBuilder << bGuidIsHash; // always true here
	IdBuilder << static_cast<uint8>(Format.GetValue());
	
	if ( GetNumLayers() == 1 && GetNumBlocks() == 1 )
	{
		// preserve broken code for common case so Ids don't change :
		// was serializing using array Num (element count) instead of byte count
		// the broken serialize here only takes 1 byte from these arrays
		// but that's benign because they don't really need to be hashed anyway (they are redundant in this case)
		
		IdBuilder.Serialize((void *)LayerFormat.GetData(), LayerFormat.Num());
		IdBuilder.Serialize((void *)Blocks.GetData(), Blocks.Num());
		IdBuilder.Serialize((void *)BlockDataOffsets.GetData(), BlockDataOffsets.Num());
	}
	else
	{
		// better version :

		if ( GetNumLayers() > 1 )
		{
			IdBuilder.Serialize((void *)LayerFormat.GetData(), ArraySizeBytes(LayerFormat));
		}
		if ( GetNumBlocks() > 1 )
		{
			IdBuilder.Serialize((void *)Blocks.GetData(), ArraySizeBytes(Blocks));
			IdBuilder.Serialize((void *)BlockDataOffsets.GetData(), ArraySizeBytes(BlockDataOffsets));
		}
	}

	// bUseHashAsGuid is true , so Id == UE::Serialization::IoHashToGuid(BulkData.GetPayloadId())
	//	however, "Id" is kept as the hash of the data before Compress
	IdBuilder << const_cast<FGuid&>(Id);

	return IdBuilder.Build();
}

FSharedBuffer FTextureSource::GetBulkDataPayload()
{
#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&BulkDataLock.Get());
#endif

	FSharedBuffer Payload = BulkData.GetPayload().Get();
	
	// Payload has the Oodle LZ Decompress done, but not the TSCF compressor
	//	(use Decompress() for that)

	return Payload;
}

void FTextureSource::OperateOnLoadedBulkData(TFunctionRef<void(const FSharedBuffer& BulkDataBuffer)> Operation)
{
	// ?? why is this operation visitor necessary ? prefer to just return the FSharedBuffer.
	//	most callers should just use GetBulkDataPayload instead.

#if WITH_EDITOR
	FScopeLock BulkDataExclusiveScope(&BulkDataLock.Get());
#endif

	checkf(LockState == ELockState::None, TEXT("OperateOnLoadedBulkData shouldn't be called in-between LockMip/UnlockMip"));

	FSharedBuffer Payload = BulkData.GetPayload().Get();

	//  note: unlike LockMip, the BulkDataLock is held the entire time during this operation
	//	  (for no reason AFAICT)
	Operation(Payload);
}

void FTextureSource::SetId(const FGuid& InId, bool bInGuidIsHash)
{
	Id = InId;
	bGuidIsHash = bInGuidIsHash;
}

#endif // WITH_EDITOR

#if WITH_EDITOR

FTextureSource::FMipData::FMipData(const FTextureSource& InSource, FSharedBuffer InData)
	: TextureSource(InSource)
	, MipData(InData)
{
}

bool FTextureSource::FMipData::GetMipData(TArray64<uint8>& OutMipData, int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const
{
	if (BlockIndex < TextureSource.GetNumBlocks() && LayerIndex < TextureSource.GetNumLayers() && MipIndex < TextureSource.GetNumMips() && !MipData.IsNull())
	{
		const int64 MipOffset = TextureSource.CalcMipOffset(BlockIndex, LayerIndex, MipIndex);
		const int64 MipSize = TextureSource.CalcMipSize(BlockIndex, LayerIndex, MipIndex);
		
		FGuardedInt64 GuardedMipEnd(MipOffset);
		GuardedMipEnd += MipSize;
		uint64 MipEnd = (uint64) GuardedMipEnd.Get(-1);

		check( MipEnd <= MipData.GetSize() );

		if ( MipEnd <= MipData.GetSize() )
		{
			OutMipData.Empty(MipSize);
			OutMipData.AddUninitialized(MipSize);
			FMemory::Memcpy(
				OutMipData.GetData(),
				(const uint8*)MipData.GetData() + MipOffset,
				MipSize
			);

			return true;
		}
	}

	return false;
}

// FSharedBuffer returned is a subview and doesn't allocate a smaller buffer - but will also hold a ref to the full allocation!
FSharedBuffer FTextureSource::FMipData::GetMipDataWithInfo(int32 BlockIndex, int32 LayerIndex, int32 MipIndex, FImageInfo& OutImageInfo) const
{
	if ( MipData.IsNull() )
	{
		return MipData;
	}

	if ( TextureSource.GetMipImageInfo(OutImageInfo,BlockIndex,LayerIndex,MipIndex) )
	{
		const int64 MipOffset = TextureSource.CalcMipOffset(BlockIndex, LayerIndex, MipIndex);
		const int64 MipSize = OutImageInfo.GetImageSizeBytes();

		FGuardedInt64 GuardedMipEnd(MipOffset);
		GuardedMipEnd += MipSize;
		uint64 MipEnd = (uint64) GuardedMipEnd.Get(-1);

		check( MipEnd <= MipData.GetSize() );

		if ( MipEnd <= MipData.GetSize() )
		{
			return FSharedBuffer::MakeView((const uint8*)MipData.GetData() + MipOffset, MipSize, MipData);
		}
	}
	
	return FSharedBuffer();
}

FSharedBuffer FTextureSource::FMipData::GetMipData(int32 BlockIndex, int32 LayerIndex, int32 MipIndex) const
{
	FImageInfo Info;
	return GetMipDataWithInfo(BlockIndex,LayerIndex,MipIndex,Info);
}

#endif //WITH_EDITOR

#if WITH_EDITOR

FTextureSource::FMipAllocation::FMipAllocation(FSharedBuffer SrcData)
	: ReadOnlyReference(SrcData)
{
}

FTextureSource::FMipAllocation::FMipAllocation(FTextureSource::FMipAllocation&& Other)
{
	*this = MoveTemp(Other);
}

FTextureSource::FMipAllocation& FTextureSource::FMipAllocation::operator =(FTextureSource::FMipAllocation&& Other)
{
	ReadOnlyReference = MoveTemp(Other.ReadOnlyReference);
	ReadWriteBuffer = MoveTemp(Other.ReadWriteBuffer);

	return *this;
}

void FTextureSource::FMipAllocation::Reset()
{
	ReadOnlyReference.Reset();
	ReadWriteBuffer = nullptr;
}

FMutableMemoryView FTextureSource::FMipAllocation::GetDataReadWriteView()
{
	if (!ReadWriteBuffer.IsValid())
	{
		CreateReadWriteBuffer(ReadOnlyReference.GetData(), ReadOnlyReference.GetSize());
	}

	return FMutableMemoryView(ReadWriteBuffer.Get(), ReadOnlyReference.GetSize());
}

FSharedBuffer FTextureSource::FMipAllocation::Release()
{
	if (ReadWriteBuffer.IsValid())
	{
		const int64 DataSize = ReadOnlyReference.GetSize();
		ReadOnlyReference.Reset();
		return FSharedBuffer::TakeOwnership(ReadWriteBuffer.Release(), DataSize, FMemory::Free);
	}
	else
	{
		return MoveTemp(ReadOnlyReference);
	}
}

void FTextureSource::FMipAllocation::CreateReadWriteBuffer(const void* SrcData, int64 DataLength)
{
	if (DataLength > 0)
	{
		ReadWriteBuffer = TUniquePtr<uint8, FDeleterFree>((uint8*)FMemory::Malloc(DataLength));
		FMemory::Memcpy(ReadWriteBuffer.Get(), SrcData, DataLength);
	}

	ReadOnlyReference = FSharedBuffer::MakeView(ReadWriteBuffer.Get(), DataLength);
}

bool FTextureSource::ComputeChannelLinearMinMax(int32 InLayerIndex, FLinearColor& OutMinColor, FLinearColor& OutMaxColor) const
{
	OutMinColor = FLinearColor(EForceInit::ForceInitToZero);
	OutMaxColor = FLinearColor(EForceInit::ForceInitToZero);

	if (CalcTotalSize() == 0)
	{
		return true;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(FTextureSource::ComputeChannelLinearMinMax);
	
	// we hold a lock throughout so that we don't unlock multiple times
	FTextureSource::FMipLock LockedMip0(ELockState::ReadOnly, const_cast<FTextureSource*>(this), 0);
	if (LockedMip0.IsValid() == false)
	{
		return false;
	}

	FLinearColor TotalMin(FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX);
	FLinearColor TotalMax(-FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX);

	for (int32 BlockIndex = 0; BlockIndex < GetNumBlocks(); BlockIndex++)
	{
		// The data is already present and locked from the mip0 lock above, this just gets us the imageview
		// Note we only look at mip 0 ; it is possible that other mips go out of the MinMax bound we find.
		// -> should probably fix this
		int32 MipIndex = 0;

		FTextureSource::FMipLock LockedBlock(ELockState::ReadOnly, const_cast<FTextureSource*>(this), BlockIndex, InLayerIndex, MipIndex);
		check(LockedBlock.IsValid()); // should be same as validity check above!!

		FLinearColor MinColor, MaxColor;
		FImageCore::ComputeChannelLinearMinMax(LockedBlock.Image, MinColor, MaxColor);

		TotalMin.R = FMath::Min(MinColor.R, TotalMin.R);
		TotalMin.G = FMath::Min(MinColor.G, TotalMin.G);
		TotalMin.B = FMath::Min(MinColor.B, TotalMin.B);
		TotalMin.A = FMath::Min(MinColor.A, TotalMin.A);

		TotalMax.R = FMath::Max(MaxColor.R, TotalMax.R);
		TotalMax.G = FMath::Max(MaxColor.G, TotalMax.G);
		TotalMax.B = FMath::Max(MaxColor.B, TotalMax.B);
		TotalMax.A = FMath::Max(MaxColor.A, TotalMax.A);
	}

	OutMinColor = TotalMin;
	OutMaxColor = TotalMax;
	return true;
}

void FTextureSource::GetLayerColorInfo(TArray<FTextureSourceLayerColorInfo> & OutLayerColorInfo) const
{
	FScopeLock BulkDataExclusiveScope(&const_cast<FCriticalSection &>(BulkDataLock.Get()));
	OutLayerColorInfo = LayerColorInfo_LockProtected;
}
void FTextureSource::SetLayerColorInfo(const TArray<FTextureSourceLayerColorInfo> & InLayerColorInfo)
{
	FScopeLock BulkDataExclusiveScope(&BulkDataLock.Get());
	int32 Num = InLayerColorInfo.Num();
	check( Num == 0 || Num == GetNumLayers() );
	LayerColorInfo_LockProtected = InLayerColorInfo;
}
void FTextureSource::ResetLayerColorInfo()
{
	FScopeLock BulkDataExclusiveScope(&BulkDataLock.Get());
	LayerColorInfo_LockProtected.Empty();
}
bool FTextureSource::HasLayerColorInfo() const
{
	FScopeLock BulkDataExclusiveScope(&const_cast<FCriticalSection &>(BulkDataLock.Get()));
	int32 Num = LayerColorInfo_LockProtected.Num();
	check( Num == 0 || Num == GetNumLayers() );
	return Num != 0;
}


// UpdateChannelMinMaxFromIncomingTextureData does not use the BulkData or CompressionFormat on the TextureSource
//	but it does use the dimensions/blocks/etc. they must be set before calling this
bool FTextureSource::UpdateChannelMinMaxFromIncomingTextureData(FMemoryView InNewTextureData)
{
	// InNewTextureData must be uncompressed
	//	if it's not, will likely hit the check on mip size below
	
	TArray<FTextureSourceLayerColorInfo> LayerColorInfo;
	LayerColorInfo.SetNum(NumLayers);

	for (int32 LayerIndex = 0; LayerIndex < NumLayers; LayerIndex++)
	{
		// some undesirable code dupe of ComputeChannelLinearMinMax, perhaps merge

		FTextureSourceLayerColorInfo& LayerInfo = LayerColorInfo[LayerIndex];

		FLinearColor TotalMin(FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX);
		FLinearColor TotalMax(-FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX);

		for (int32 BlockIndex = 0; BlockIndex < GetNumBlocks(); BlockIndex++)
		{
			// note: only does mip0 of each layer/block !!
			// -> should probably fix this
			int32 MipIndex = 0;
			
			FImageView Image;
			verify( GetMipImageInfo(Image,BlockIndex,LayerIndex,MipIndex) );

			int64 MipOffset = CalcMipOffset(BlockIndex, LayerIndex, MipIndex);
			int64 MipSize = Image.GetImageSizeBytes();

			FMemoryView MipView = InNewTextureData.Mid(MipOffset, MipSize);

			if (MipView.GetSize() == MipSize)
			{
				Image.RawData = (void*)MipView.GetData();

				FLinearColor MinColor, MaxColor;
				FImageCore::ComputeChannelLinearMinMax(Image, MinColor, MaxColor);

				TotalMin.R = FMath::Min(MinColor.R, TotalMin.R);
				TotalMin.G = FMath::Min(MinColor.G, TotalMin.G);
				TotalMin.B = FMath::Min(MinColor.B, TotalMin.B);
				TotalMin.A = FMath::Min(MinColor.A, TotalMin.A);

				TotalMax.R = FMath::Max(MaxColor.R, TotalMax.R);
				TotalMax.G = FMath::Max(MaxColor.G, TotalMax.G);
				TotalMax.B = FMath::Max(MaxColor.B, TotalMax.B);
				TotalMax.A = FMath::Max(MaxColor.A, TotalMax.A);
			}
			else
			{
				UE_LOGF(LogTexture, Error, "Invalid mip size in texture source init: passed in size doesn't accomodate all mips!");
				ResetLayerColorInfo();
				return false;
			}
		} // end each block

		LayerInfo.ColorMax = TotalMax;
		LayerInfo.ColorMin = TotalMin;
	} // end each layer

	SetLayerColorInfo(LayerColorInfo);

	return true;
}

bool FTextureSource::UpdateChannelLinearMinMax()
{
	
	// we hold a lock throughout so that we don't unlock multiple times
	FTextureSource::FMipLock LockedMip0(ELockState::ReadOnly, const_cast<FTextureSource*>(this), 0);
	if (LockedMip0.IsValid() == false)
	{
		ResetLayerColorInfo();
		return false;
	}
	
	TArray<FTextureSourceLayerColorInfo> LayerColorInfo;
	LayerColorInfo.SetNum(NumLayers);

	for (int32 LayerIndex = 0; LayerIndex < NumLayers; LayerIndex++)
	{
		FTextureSourceLayerColorInfo& LayerInfo = LayerColorInfo[LayerIndex];

		if ( ! ComputeChannelLinearMinMax(LayerIndex, LayerInfo.ColorMin, LayerInfo.ColorMax) )
		{
			ResetLayerColorInfo();
			return false;
		}
	}
	
	SetLayerColorInfo(LayerColorInfo);

	return true;
}

void FTextureSource::InitLayeredImpl(
	int32 NewSizeX,
	int32 NewSizeY,
	int32 NewNumSlices,
	int32 NewNumLayers,
	int32 NewNumMips,
	const ETextureSourceFormat* NewLayerFormat)
{
	Reset();
	SizeX = NewSizeX;
	SizeY = NewSizeY;
	NumLayers = NewNumLayers;
	NumSlices = NewNumSlices;
	NumMips = NewNumMips;
	
	// VT can exceed the size limit of MAX_TEXTURE_MIP_COUNT
	//  but doesn't have all those mips
	check( NewNumMips <= MAX_TEXTURE_MIP_COUNT );
	// NumSlices could be volume size Z or not
	check( NewNumMips <= GetFullMipCount(SizeX,SizeY,GetVolumeSizeZ()) );

	Format = NewLayerFormat[0];
	LayerFormat.SetNum(NewNumLayers, EAllowShrinking::Yes);
	for (int i = 0; i < NewNumLayers; ++i)
	{
		LayerFormat[i] = NewLayerFormat[i];
	}

	BlockDataOffsets.Add(0);

	CheckTextureIsUnlocked(TEXT("InitLayered"));
}

void FTextureSource::InitBlockedImpl(const ETextureSourceFormat* InLayerFormats,
	const FTextureSourceBlock* InBlocks,
	int32 InNumLayers,
	int32 InNumBlocks)
{
	check(InNumBlocks > 0);
	check(InNumLayers > 0);

	Reset();

	BaseBlockX = InBlocks[0].BlockX;
	BaseBlockY = InBlocks[0].BlockY;
	SizeX = InBlocks[0].SizeX;
	SizeY = InBlocks[0].SizeY;
	NumSlices = InBlocks[0].NumSlices;
	NumMips = InBlocks[0].NumMips;
	
	check( NumMips <= GetFullMipCount(SizeX,SizeY) );

	NumLayers = InNumLayers;
	Format = InLayerFormats[0];

	// Blocks is of size NumBlocks-1 , and 0th block is in the TextureSource
	Blocks.Reserve(InNumBlocks - 1);
	for (int32 BlockIndex = 1; BlockIndex < InNumBlocks; ++BlockIndex)
	{
		Blocks.Add(InBlocks[BlockIndex]);
	}

	// LayerFormat is of size NumLayers, and Format == LayerFormat[0]
	LayerFormat.SetNum(InNumLayers, EAllowShrinking::Yes);
	for (int i = 0; i < InNumLayers; ++i)
	{
		LayerFormat[i] = InLayerFormats[i];
	}

	EnsureBlocksAreSorted(); // this resizes and fills out the BlockDataOffsets

	CheckTextureIsUnlocked(TEXT("InitBlockedImpl"));
}

namespace
{
struct FSortedTextureSourceBlock
{
	FTextureSourceBlock Block;
	int64 DataOffset;
	int32 SourceBlockIndex;
	int32 SortKey;
};
inline bool operator<(const FSortedTextureSourceBlock& Lhs, const FSortedTextureSourceBlock& Rhs)
{
	return Lhs.SortKey < Rhs.SortKey;
}
} // namespace

bool FTextureSource::EnsureBlocksAreSorted()
{
	// confusingly, EnsureBlocksAreSorted does not sort the offsets if they already exist
	// it populates the BlockDataOffsets in sorted order if it does not exist
	//	  sort order is by XY, not offset
	// also for non-UDIM it ensure you have a 1-entry array with [0]==0

	// BlockDataOffsets is of size NumBlocks, even when NumBlocks==1
	const int32 NumBlocks = GetNumBlocks();
	if (BlockDataOffsets.Num() == NumBlocks)
	{
		// do nothing if BlockDataOffsets is already set up
		return false;
	}

	BlockDataOffsets.Empty(NumBlocks);
	if (NumBlocks > 1)
	{
		const FIntPoint SizeInBlocks = GetSizeInBlocks();

		TArray<FSortedTextureSourceBlock> SortedBlocks;
		SortedBlocks.Empty(NumBlocks);

		int64 CurrentDataOffset = 0;
		for (int32 BlockIndex = 0; BlockIndex < NumBlocks; ++BlockIndex)
		{
			FSortedTextureSourceBlock& SortedBlock = SortedBlocks.AddDefaulted_GetRef();
			GetBlock(BlockIndex, SortedBlock.Block);
			SortedBlock.SourceBlockIndex = BlockIndex;
			SortedBlock.DataOffset = CurrentDataOffset;
			// note: Sort is by XY position, NOT by DataOffset
			SortedBlock.SortKey = SortedBlock.Block.BlockY * SizeInBlocks.X + SortedBlock.Block.BlockX;
			CurrentDataOffset += CalcBlockSize(SortedBlock.Block);
		}
		SortedBlocks.Sort();

		BlockDataOffsets.Add(SortedBlocks[0].DataOffset);
		BaseBlockX = SortedBlocks[0].Block.BlockX;
		BaseBlockY = SortedBlocks[0].Block.BlockY;
		SizeX = SortedBlocks[0].Block.SizeX;
		SizeY = SortedBlocks[0].Block.SizeY;
		NumSlices = SortedBlocks[0].Block.NumSlices;
		NumMips = SortedBlocks[0].Block.NumMips;
		for (int32 BlockIndex = 1; BlockIndex < NumBlocks; ++BlockIndex)
		{
			const FSortedTextureSourceBlock& SortedBlock = SortedBlocks[BlockIndex];
			BlockDataOffsets.Add(SortedBlock.DataOffset);
			Blocks[BlockIndex - 1] = SortedBlock.Block;
		}
	}
	else
	{
		BlockDataOffsets.Add(0);
	}

	return true;
}
#endif //WITH_EDITOR
