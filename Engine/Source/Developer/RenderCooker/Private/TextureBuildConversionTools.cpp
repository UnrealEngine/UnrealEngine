// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RenderCooker/TextureBuildConversionTools.h"

#if WITH_EDITOR

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "ChildTextureFormat.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/SharedString.h"
#include "Containers/UnrealString.h"
#include "DerivedDataBuild.h"
#include "DerivedDataBuildAction.h"
#include "DerivedDataBuildOutput.h"
#include "DerivedDataBuildWorker.h"
#include "DerivedDataCache.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataValue.h"
#include "DerivedDataValueId.h"
#include "Engine/Texture.h"
#include "Engine/TexturePlatformData.h"
#include "EngineCoreLogs.h"
#include "Features/IModularFeatures.h"
#include "HAL/UnrealMemory.h"
#include "ImageCore.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITextureFormat.h"
#include "Memory/CompositeBuffer.h"
#include "Memory/MemoryView.h"
#include "Memory/SharedBuffer.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
#include "Modules/ModuleManager.h"
#include "RenderCooker/TextureBuildData.h"
#include "Serialization/CompactBinary.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/StrongObjectPtr.h"
#include "String/Find.h"
#include "TextureBuildOutput.h"
#include "TextureBuildUtilities.h"
#include "TextureCompressorModule.h"
#include "TextureDerivedData.h"
#include "TextureDerivedDataBuildUtils.h"
#include "TextureDerivedDataTask.h"
#include "TextureFormatManager.h"

void GetTextureDerivedDataKeyFromSuffix(const FString& KeySuffix, FString& OutKey);

namespace UE::TextureDerivedData
{

using namespace UE::DerivedData;

using FBuildOutputValues = TArray<TPair<FValueId, FValue>>;

/** Every mip of a platform data that has bytes of its own, copied out of its bulk data or its cache references. */
struct FLoadedMips
{
	TArray<void*> Data;
	TArray<int64> Sizes;
	int32 Num = 0;

	FLoadedMips() = default;
	FLoadedMips(const FLoadedMips&) = delete;
	FLoadedMips& operator=(const FLoadedMips&) = delete;

	~FLoadedMips()
	{
		for (void* MipData : Data)
		{
			FMemory::Free(MipData);
		}
	}

	bool Load(FTexturePlatformData& PlatformData, FStringView TexturePath)
	{
		check(Num == 0);
		// A packed mip tail holds the bytes of all its mips in its first mip.
		const int32 NumMipsInTail = PlatformData.GetNumMipsInTail();
		const int32 NumLoadableMips = PlatformData.Mips.Num() - (NumMipsInTail > 0 ? NumMipsInTail - 1 : 0);
		if (NumLoadableMips <= 0)
		{
			return false;
		}
		Data.SetNumZeroed(NumLoadableMips);
		Sizes.SetNumZeroed(NumLoadableMips);
		if (!PlatformData.TryLoadMipsWithSizes(0, Data.GetData(), Sizes.GetData(), TexturePath))
		{
			return false;
		}
		Num = NumLoadableMips;
		return true;
	}

	FMemoryView GetMip(int32 MipIndex) const
	{
		return FMemoryView(Data[MipIndex], static_cast<uint64>(Sizes[MipIndex]));
	}
};

/** Returns whether two platform data hold the same texture, describing the first difference when they do not. */
static bool ArePlatformDataIdentical(
	const FTexturePlatformData& A,
	const FLoadedMips& MipsA,
	const FTexturePlatformData& B,
	const FLoadedMips& MipsB,
	FString& OutDifference)
{
	if (A.PixelFormat != B.PixelFormat)
	{
		OutDifference = FString::Printf(TEXT("pixel format %s vs %s"), GetPixelFormatString(A.PixelFormat), GetPixelFormatString(B.PixelFormat));
		return false;
	}
	if (A.SizeX != B.SizeX || A.SizeY != B.SizeY || A.GetNumSlices() != B.GetNumSlices() || A.IsCubemap() != B.IsCubemap())
	{
		OutDifference = FString::Printf(TEXT("dimensions %dx%dx%d%s vs %dx%dx%d%s"),
			A.SizeX, A.SizeY, A.GetNumSlices(), A.IsCubemap() ? TEXT(" cube") : TEXT(""),
			B.SizeX, B.SizeY, B.GetNumSlices(), B.IsCubemap() ? TEXT(" cube") : TEXT(""));
		return false;
	}
	if (A.GetNumMipsInTail() != B.GetNumMipsInTail() || A.GetExtData() != B.GetExtData())
	{
		OutDifference = FString::Printf(TEXT("mip tail %d (ext %d) vs %d (ext %d)"), A.GetNumMipsInTail(), A.GetExtData(), B.GetNumMipsInTail(), B.GetExtData());
		return false;
	}
	if (A.Mips.Num() != B.Mips.Num() || MipsA.Num != MipsB.Num)
	{
		OutDifference = FString::Printf(TEXT("mip count %d (%d with data) vs %d (%d with data)"), A.Mips.Num(), MipsA.Num, B.Mips.Num(), MipsB.Num);
		return false;
	}
	for (int32 MipIndex = 0; MipIndex < A.Mips.Num(); ++MipIndex)
	{
		const FTexture2DMipMap& MipA = A.Mips[MipIndex];
		const FTexture2DMipMap& MipB = B.Mips[MipIndex];
		if (MipA.SizeX != MipB.SizeX || MipA.SizeY != MipB.SizeY || MipA.SizeZ != MipB.SizeZ)
		{
			OutDifference = FString::Printf(TEXT("mip %d dimensions %dx%dx%d vs %dx%dx%d"), MipIndex, MipA.SizeX, MipA.SizeY, MipA.SizeZ, MipB.SizeX, MipB.SizeY, MipB.SizeZ);
			return false;
		}
		if (MipA.IsPagedToDerivedData() != MipB.IsPagedToDerivedData())
		{
			OutDifference = FString::Printf(TEXT("mip %d is %s vs %s"), MipIndex,
				MipA.IsPagedToDerivedData() ? TEXT("streamed") : TEXT("inline"),
				MipB.IsPagedToDerivedData() ? TEXT("streamed") : TEXT("inline"));
			return false;
		}
	}
	for (int32 MipIndex = 0; MipIndex < MipsA.Num; ++MipIndex)
	{
		if (!MipsA.GetMip(MipIndex).EqualBytes(MipsB.GetMip(MipIndex)))
		{
			OutDifference = FString::Printf(TEXT("mip %d bytes (%" INT64_FMT " vs %" INT64_FMT " bytes)"), MipIndex, MipsA.Sizes[MipIndex], MipsB.Sizes[MipIndex]);
			return false;
		}
	}
	if (A.CPUCopy.IsValid() != B.CPUCopy.IsValid())
	{
		OutDifference = TEXT("CPU copy presence");
		return false;
	}
	if (A.CPUCopy.IsValid())
	{
		const FSharedImage& CopyA = *A.CPUCopy;
		const FSharedImage& CopyB = *B.CPUCopy;
		if (CopyA.SizeX != CopyB.SizeX || CopyA.SizeY != CopyB.SizeY || CopyA.NumSlices != CopyB.NumSlices ||
			CopyA.Format != CopyB.Format || CopyA.GammaSpace != CopyB.GammaSpace || CopyA.RawData != CopyB.RawData)
		{
			OutDifference = TEXT("CPU copy");
			return false;
		}
	}
	return true;
}

/** A texture as the legacy cache holds it, with what a texture build function would output alongside its mips. */
struct FLegacyTexture
{
	FTexturePlatformData PlatformData;
	FLoadedMips Mips;
	FEncodedTextureDescription Description;
	FEncodedTextureExtendedData ExtendedData;

	bool Fetch(const UTexture& Texture, TArrayView<FTextureBuildSettings> SettingsPerLayer, FStringView TexturePath)
	{
		return FetchLegacyTexturePlatformData(Texture, SettingsPerLayer, PlatformData) && Mips.Load(PlatformData, TexturePath);
	}

	void DescribeAsBuilt(const FTextureBuildSettings& Settings)
	{
		Settings.GetEncodedTextureDescriptionWithPixelFormat(&Description, PlatformData.PixelFormat,
			PlatformData.Mips[0].SizeX, PlatformData.Mips[0].SizeY, PlatformData.GetNumSlices(), PlatformData.Mips.Num());
	}

	/** The extended data that a texture build function writes for a texture that no tiler has processed. */
	void SetExtendedDataFromMips()
	{
		ExtendedData = FEncodedTextureExtendedData();
		ExtendedData.NumMipsInTail = PlatformData.GetNumMipsInTail();
		ExtendedData.ExtData = PlatformData.GetExtData();
		ExtendedData.MipSizesInBytes.Reserve(Mips.Num);
		for (int32 MipIndex = 0; MipIndex < Mips.Num; ++MipIndex)
		{
			ExtendedData.MipSizesInBytes.Add(static_cast<uint64>(Mips.Sizes[MipIndex]));
		}
	}

	bool DoMipsMatchExtendedData() const
	{
		if (Mips.Num != Description.GetNumEncodedMips(&ExtendedData) || Mips.Num > ExtendedData.MipSizesInBytes.Num())
		{
			return false;
		}
		for (int32 MipIndex = 0; MipIndex < Mips.Num; ++MipIndex)
		{
			if (ExtendedData.MipSizesInBytes[MipIndex] != static_cast<uint64>(Mips.Sizes[MipIndex]))
			{
				return false;
			}
		}
		return true;
	}

	/** Makes the values that a texture build function outputs for this texture. */
	FBuildOutputValues MakeBuildOutputValues() const
	{
		UE::TextureBuildUtilities::FTextureBuildOutput Output;
		Output.TextureDescription = Description;
		Output.TextureExtendedData = ExtendedData;
		Output.EngineParameters = GenerateTextureEngineParameters();
		Output.NumEncodedMips = Description.GetNumEncodedMips(&ExtendedData);
		Output.NumStreamingMips = Description.GetNumStreamingMips(&ExtendedData, Output.EngineParameters);
		// The extended data was either made from the loaded mips or checked against them.
		check(Output.NumEncodedMips == Mips.Num && Output.NumStreamingMips <= Output.NumEncodedMips);
		for (int32 MipIndex = 0; MipIndex < Mips.Num; ++MipIndex)
		{
			Output.MipBuffers.Add(FSharedBuffer::Clone(Mips.GetMip(MipIndex)));
		}
		if (PlatformData.CPUCopy.IsValid())
		{
			FCbObject ImageInfo;
			PlatformData.CPUCopy->ImageInfoToCompactBinary(ImageInfo);
			Output.CPUCopyImageInfo = ImageInfo.GetBuffer();
			Output.CPUCopyRawData = FSharedBuffer::Clone(PlatformData.CPUCopy->RawData.GetData(), static_cast<uint64>(PlatformData.CPUCopy->RawData.Num()));
		}

		FBuildOutputValues Values;
		UE::TextureBuildUtilities::VisitTextureBuildOutputValues(Output, [&Values](FUtf8StringView Name, const FCompositeBuffer& Data)
		{
			Values.Emplace(FValueId::FromName(Name), FValue::Compress(Data));
		});
		return Values;
	}
};

/**
 * Answers the build system's request to execute a texture build with values taken from the legacy cache.
 *
 * The build job asks a worker executor to build an action after its cache query misses and before it builds
 * locally, and stores what the executor returns under the cache key of the action. Returning the legacy data
 * from here therefore stores it exactly where and how a build would.
 */
class FLegacyCacheBuildExecutor final : public IBuildWorkerExecutor
{
public:
	FLegacyCacheBuildExecutor()
	{
		IModularFeatures::Get().RegisterModularFeature(FeatureName, this);
	}

	~FLegacyCacheBuildExecutor()
	{
		IModularFeatures::Get().UnregisterModularFeature(FeatureName, this);
	}

	void SetOutput(FStringView TexturePath, FUtf8StringView Function, FBuildOutputValues&& Values)
	{
		TUniqueLock Lock(Mutex);
		Outputs.Emplace(MakeOutputName(TexturePath, Function), FOutput{MoveTemp(Values), false});
	}

	bool WasOutputUsed(FStringView TexturePath, FUtf8StringView Function) const
	{
		TUniqueLock Lock(Mutex);
		const FOutput* Output = Outputs.Find(MakeOutputName(TexturePath, Function));
		return Output && Output->bUsed;
	}

	void ResetOutputs()
	{
		TUniqueLock Lock(Mutex);
		Outputs.Reset();
	}

	virtual void Build(
		const FBuildAction& Action,
		const FOptionalBuildInputs& Inputs,
		const FBuildPolicy& Policy,
		IBuild& BuildSystem,
		IRequestOwner& Owner,
		FOnBuildWorkerActionComplete&& OnComplete) override
	{
		FOptionalBuildOutput Output;
		{
			TUniqueLock Lock(Mutex);
			if (FOutput* Found = Outputs.Find(MakeOutputName(Action.GetName(), Action.GetFunction())))
			{
				FBuildOutputBuilder OutputBuilder = BuildSystem.CreateOutput(Action.GetName(), Action.GetFunction());
				for (const TPair<FValueId, FValue>& Value : Found->Values)
				{
					OutputBuilder.AddValue(Value.Key, Value.Value);
				}
				Output = OutputBuilder.Build();
				Found->bUsed = true;
			}
		}
		// Without an output the job goes on to build the action locally.
		const EStatus Status = Output ? EStatus::Ok : EStatus::Error;
		OnComplete({Action.GetKey(), MoveTemp(Output), {}, Status});
	}

	virtual TConstArrayView<FUtf8StringView> GetHostPlatforms() const override
	{
		return {};
	}

private:
	struct FOutput
	{
		FBuildOutputValues Values;
		bool bUsed = false;
	};

	static FString MakeOutputName(FStringView TexturePath, FUtf8StringView Function)
	{
		return WriteToString<512>(TexturePath, TEXTVIEW("|"), Function).ToString();
	}

	mutable FMutex Mutex;
	TMap<FString, FOutput> Outputs;
};

/** Whether a texture build function can build the texture: it needs one layer, no virtual texturing, and a build function for the format. */
static bool TryFindTextureBuildFunction(const UTexture& Texture, TConstArrayView<FTextureBuildSettings> SettingsPerLayer, FUtf8SharedString& OutFunction)
{
	if (Texture.GetPartial<FTextureBuildData>().Source.GetNumLayers() != 1 || SettingsPerLayer.Num() != 1)
	{
		return false;
	}
	const FTextureBuildSettings& Settings = SettingsPerLayer[0];
	// Decoding for the PC appends builds that only the editor's own platform data uses.
	if (Settings.bVirtualStreamable || Settings.bDecodeForPCUsage)
	{
		return false;
	}
	OutFunction = FindTextureBuildFunction(Settings.Tiler ? Settings.BaseTextureFormatName : Settings.TextureFormatName);
	return !OutFunction.IsEmpty();
}

/** Runs the texture build of one format to completion. Returns whether it produced a texture. */
static bool RunTextureBuild(UTexture& Texture, const FTextureBuildSettings& Settings, ETextureCacheFlags Flags, FTexturePlatformData& OutPlatformData, bool& bOutFoundInCache)
{
	bOutFoundInCache = false;
	const TUniquePtr<FTextureAsyncCacheDerivedDataTask> Task(
		CreateTextureBuildTask(Texture, OutPlatformData, nullptr, Settings, nullptr, nullptr, EQueuedWorkPriority::Normal, Flags));
	if (!Task)
	{
		return false;
	}
	Task->Wait();
	uint64 ProcessedByteCount = 0;
	Task->Finalize(bOutFoundInCache, ProcessedByteCount);
	return !OutPlatformData.Mips.IsEmpty();
}

static void GetCookedSettings(const UTexture& Texture, const ITargetPlatform& TargetPlatform, TArray<TArray<FTextureBuildSettings>>& OutSettingsPerFormatPerLayer)
{
	// A cook asks for both sets of settings when it has two, so each one is a format to process in its own right.
	TArray<TArray<FTextureBuildSettings>> SettingsFetch;
	TArray<FString> LegacyCacheKeys;
	GetCookedPlatformBuildSettings(Texture, &TargetPlatform, SettingsFetch, OutSettingsPerFormatPerLayer, LegacyCacheKeys);
	OutSettingsPerFormatPerLayer.Append(MoveTemp(SettingsFetch));
}

/** The cache key of the serialized platform data that the legacy build stores for a format. */
static FCacheKey GetLegacyCacheKey(const UTexture& Texture, TArrayView<FTextureBuildSettings> SettingsPerLayer)
{
	FString KeySuffix;
	GetTextureDerivedDataKeySuffix(Texture, SettingsPerLayer.GetData(), KeySuffix);
	FString LegacyKey;
	GetTextureDerivedDataKeyFromSuffix(KeySuffix, LegacyKey);
	return ConvertLegacyCacheKey(LegacyKey);
}

bool IsLegacyCachePlatformDataRequest(FStringView RequestName, FStringView& OutTexturePath)
{
	// A request for part of a texture is named with the texture path and a bracketed suffix.
	const int32 SuffixIndex = UE::String::FindFirst(RequestName, TEXTVIEW(" ["));
	if (SuffixIndex == INDEX_NONE)
	{
		OutTexturePath = RequestName;
		return true;
	}
	OutTexturePath = RequestName.Left(SuffixIndex);
	return RequestName.RightChop(SuffixIndex) == FetchFirstCacheRequestSuffix;
}

const TCHAR* LexToString(ETextureCacheCopyResult Result)
{
	static const TCHAR* const Names[] =
	{
		TEXT("Copied"),
		TEXT("AlreadyPresent"),
		TEXT("PresentButDifferent"),
		TEXT("NotRequested"),
		TEXT("LegacyDataMissing"),
		TEXT("Unsupported"),
		TEXT("Failed"),
	};
	static_assert(UE_ARRAY_COUNT(Names) == static_cast<int32>(ETextureCacheCopyResult::Count), "Add a name for every ETextureCacheCopyResult.");
	return Result < ETextureCacheCopyResult::Count ? Names[static_cast<int32>(Result)] : TEXT("<Invalid>");
}

const TCHAR* LexToString(ETextureBuildCompareResult Result)
{
	static const TCHAR* const Names[] =
	{
		TEXT("Identical"),
		TEXT("Different"),
		TEXT("Nondeterministic"),
		TEXT("NotRequested"),
		TEXT("Unsupported"),
		TEXT("Failed"),
	};
	static_assert(UE_ARRAY_COUNT(Names) == static_cast<int32>(ETextureBuildCompareResult::Count), "Add a name for every ETextureBuildCompareResult.");
	return Result < ETextureBuildCompareResult::Count ? Names[static_cast<int32>(Result)] : TEXT("<Invalid>");
}

/** One format of a texture on its way from the legacy cache to its build cache record. */
struct FLegacyCacheCopyFormat
{
	TArray<FTextureBuildSettings> SettingsPerLayer;
	/** The build function of the format, or of its base format when it has a tiler. */
	FUtf8SharedString Function;
	TUniquePtr<FLegacyTexture> Legacy;
	/** The texture before tiling, for a format with a tiler. Its build is the input of the tiling build. */
	TUniquePtr<FLegacyTexture> LegacyLinear;

	/** The build function whose output is the texture that the cook uses. */
	FUtf8StringView GetFinalFunction() const
	{
		const ITextureTiler* Tiler = SettingsPerLayer[0].Tiler;
		return Tiler ? Tiler->GetBuildFunctionName() : FUtf8StringView(Function);
	}
};

/**
 * Reads the legacy cache data of a format and describes it as its build functions would.
 * Returns the result for a format that cannot be copied, and no result for one that is ready to copy.
 */
static TOptional<ETextureCacheCopyResult> FetchLegacyCacheFormat(
	const UTexture& Texture,
	const FString& TexturePath,
	FLegacyCacheCopyFormat& Format)
{
	if (!TryFindTextureBuildFunction(Texture, Format.SettingsPerLayer, Format.Function))
	{
		return ETextureCacheCopyResult::Unsupported;
	}

	const FTextureBuildSettings& Settings = Format.SettingsPerLayer[0];
	TUniquePtr<FLegacyTexture> Legacy = MakeUnique<FLegacyTexture>();
	if (!Legacy->Fetch(Texture, Format.SettingsPerLayer, TexturePath))
	{
		return ETextureCacheCopyResult::LegacyDataMissing;
	}

	if (!Settings.Tiler)
	{
		Legacy->DescribeAsBuilt(Settings);
		Legacy->SetExtendedDataFromMips();
		Format.Legacy = MoveTemp(Legacy);
		return {};
	}

	const ITextureFormat* TextureFormat = GetTextureFormatManager()->FindTextureFormat(Settings.TextureFormatName);
	const FChildTextureFormat* ChildFormat = TextureFormat ? TextureFormat->GetChildFormat() : nullptr;
	if (!ChildFormat)
	{
		UE_LOGF(LogTexture, Warning, "Cannot copy the legacy cache of %ls: format %ls has a tiler and no base format.", *TexturePath, *Settings.TextureFormatName.ToString());
		return ETextureCacheCopyResult::Failed;
	}
	TArray<FTextureBuildSettings, TInlineAllocator<1>> LinearSettingsPerLayer;
	LinearSettingsPerLayer.Add(ChildFormat->GetBaseTextureBuildSettings(Settings));
	TUniquePtr<FLegacyTexture> LegacyLinear = MakeUnique<FLegacyTexture>();
	if (!LegacyLinear->Fetch(Texture, LinearSettingsPerLayer, TexturePath))
	{
		return ETextureCacheCopyResult::LegacyDataMissing;
	}
	LegacyLinear->DescribeAsBuilt(LinearSettingsPerLayer[0]);
	LegacyLinear->SetExtendedDataFromMips();

	// The tiling build function describes its output with the description of the linear texture and the
	// extended data that the tiler computes from it.
	Legacy->Description = LegacyLinear->Description;
	Legacy->ExtendedData = Settings.Tiler->GetExtendedDataForTexture(Legacy->Description, static_cast<int8>(LinearSettingsPerLayer[0].LODBias));
	if (!Legacy->DoMipsMatchExtendedData())
	{
		UE_LOGF(LogTexture, Warning, "Cannot copy the legacy cache of %ls: its tiled mips do not have the sizes that the tiler of %ls reports.", *TexturePath, *Settings.TextureFormatName.ToString());
		return ETextureCacheCopyResult::Failed;
	}
	Format.Legacy = MoveTemp(Legacy);
	Format.LegacyLinear = MoveTemp(LegacyLinear);
	return {};
}

static void OfferLegacyData(FLegacyCacheBuildExecutor& Executor, const FString& TexturePath, const FLegacyCacheCopyFormat& Format)
{
	if (Format.LegacyLinear)
	{
		Executor.SetOutput(TexturePath, Format.Function, Format.LegacyLinear->MakeBuildOutputValues());
	}
	Executor.SetOutput(TexturePath, Format.GetFinalFunction(), Format.Legacy->MakeBuildOutputValues());
}

/**
 * Returns whether the cache has the build cache record of a format.
 * A build completes whether or not the cache kept what it stored, so a copy asks again to find out.
 */
static bool IsBuildCacheRecordStored(FLegacyCacheBuildExecutor& Executor, UTexture& Texture, const FString& TexturePath, const FLegacyCacheCopyFormat& Format)
{
	// With the legacy data on offer, a missing record costs a second copy rather than a compression of the texture.
	OfferLegacyData(Executor, TexturePath, Format);
	FTexturePlatformData BuildPlatformData;
	bool bFoundInCache = false;
	RunTextureBuild(Texture, Format.SettingsPerLayer[0], ETextureCacheFlags::None, BuildPlatformData, bFoundInCache);
	Executor.ResetOutputs();
	return bFoundInCache;
}

/**
 * Runs the texture build of a format with its legacy data on offer to the build system.
 * Returns whether the texture build ended up with the legacy data, from the cache or from the offer.
 */
static bool TryCopyLegacyCacheFormat(
	FLegacyCacheBuildExecutor& Executor,
	UTexture& Texture,
	const FString& TexturePath,
	const FLegacyCacheCopyFormat& Format,
	ETextureCacheFlags Flags,
	bool& bOutFoundInCache,
	FString& OutDifference)
{
	OfferLegacyData(Executor, TexturePath, Format);
	FTexturePlatformData BuildPlatformData;
	const bool bRan = RunTextureBuild(Texture, Format.SettingsPerLayer[0], Flags | ETextureCacheFlags::InlineMips, BuildPlatformData, bOutFoundInCache);
	const bool bUsedLegacyData = Executor.WasOutputUsed(TexturePath, Format.GetFinalFunction());
	Executor.ResetOutputs();

	FLoadedMips BuildMips;
	if (!bRan || !BuildMips.Load(BuildPlatformData, TexturePath))
	{
		OutDifference = TEXT("the texture build produced no texture");
		return false;
	}
	// A build that neither hit the cache nor took the legacy data compressed the texture itself.
	if (!bOutFoundInCache && !bUsedLegacyData)
	{
		OutDifference = TEXT("the texture build did not ask for the legacy data");
		return false;
	}
	return ArePlatformDataIdentical(Format.Legacy->PlatformData, Format.Legacy->Mips, BuildPlatformData, BuildMips, OutDifference);
}

/** Copies one format whose legacy data has been read. */
static ETextureCacheCopyResult CopyLegacyCacheFormat(
	FLegacyCacheBuildExecutor& Executor,
	UTexture& Texture,
	const FString& TexturePath,
	const FLegacyCacheCopyFormat& Format,
	ETextureCacheCopyOverwrite Overwrite)
{
	const FString FormatName = Format.SettingsPerLayer[0].TextureFormatName.ToString();

	bool bFoundInCache = false;
	FString Difference;
	if (TryCopyLegacyCacheFormat(Executor, Texture, TexturePath, Format, ETextureCacheFlags::None, bFoundInCache, Difference))
	{
		if (bFoundInCache)
		{
			return ETextureCacheCopyResult::AlreadyPresent;
		}
		if (IsBuildCacheRecordStored(Executor, Texture, TexturePath, Format))
		{
			return ETextureCacheCopyResult::Copied;
		}
		UE_LOGF(LogTexture, Warning, "Failed to copy the legacy cache of %ls (%ls): the cache did not keep the build cache record.", *TexturePath, *FormatName);
		return ETextureCacheCopyResult::Failed;
	}
	if (!bFoundInCache)
	{
		UE_LOGF(LogTexture, Warning, "Failed to copy the legacy cache of %ls (%ls): %ls.", *TexturePath, *FormatName, *Difference);
		return ETextureCacheCopyResult::Failed;
	}
	if (Overwrite == ETextureCacheCopyOverwrite::No)
	{
		UE_LOGF(LogTexture, Display, "The build cache record of %ls (%ls) differs from the legacy cache: %ls.", *TexturePath, *FormatName, *Difference);
		return ETextureCacheCopyResult::PresentButDifferent;
	}
	// A forced rebuild skips the cache query, so the build system asks for the legacy data and stores it over the record.
	if (!TryCopyLegacyCacheFormat(Executor, Texture, TexturePath, Format, ETextureCacheFlags::ForceRebuild, bFoundInCache, Difference))
	{
		UE_LOGF(LogTexture, Warning, "Failed to overwrite the build cache record of %ls (%ls): %ls.", *TexturePath, *FormatName, *Difference);
		return ETextureCacheCopyResult::Failed;
	}
	// The record that was there differs, so finding the legacy data now shows that the cache kept the new one.
	if (TryCopyLegacyCacheFormat(Executor, Texture, TexturePath, Format, ETextureCacheFlags::None, bFoundInCache, Difference) && bFoundInCache)
	{
		return ETextureCacheCopyResult::Copied;
	}
	UE_LOGF(LogTexture, Warning, "Failed to overwrite the build cache record of %ls (%ls): the cache did not keep the new record.", *TexturePath, *FormatName);
	return ETextureCacheCopyResult::Failed;
}

/** A texture whose legacy cache data has been read and that waits to be copied. */
struct FLegacyCacheCopyTexture
{
	TStrongObjectPtr<UTexture> Texture;
	TArray<FLegacyCacheCopyFormat> Formats;
	TArray<FCacheKey> LegacyKeyPerFormat;
	/** Parallel to LegacyKeyPerFormat. A format that is ready to copy counts as failed until its copy succeeds. */
	TArray<ETextureCacheCopyResult> ResultPerFormat;
};

struct FLegacyCacheCopyState
{
	FLegacyCacheBuildExecutor Executor;
	TArray<FLegacyCacheCopyTexture> Textures;
};

FTextureLegacyCacheCopier::FTextureLegacyCacheCopier()
	: State(MakePimpl<FLegacyCacheCopyState>())
{
}

FTextureLegacyCacheCopier::~FTextureLegacyCacheCopier() = default;

bool FTextureLegacyCacheCopier::CanCopy() const
{
	return GetBuild().GetWorkerExecutor() == &State->Executor;
}

void FTextureLegacyCacheCopier::AddTexture(
	UTexture& Texture,
	TConstArrayView<const ITargetPlatform*> TargetPlatforms,
	TFunctionRef<bool (const FCacheKey& LegacyKey)> WasLegacyKeyRequested)
{
	check(IsInGameThread());

	const FString TexturePath = Texture.GetPathName();

	TArray<TArray<FTextureBuildSettings>> SettingsPerFormatPerLayer;
	for (const ITargetPlatform* TargetPlatform : TargetPlatforms)
	{
		if (!Texture.CanBuildPlatformData(TargetPlatform))
		{
			continue;
		}
		TArray<TArray<FTextureBuildSettings>> PlatformSettingsPerFormatPerLayer;
		GetCookedSettings(Texture, *TargetPlatform, PlatformSettingsPerFormatPerLayer);
		SettingsPerFormatPerLayer.Append(MoveTemp(PlatformSettingsPerFormatPerLayer));
	}

	FLegacyCacheCopyTexture& Added = State->Textures.AddDefaulted_GetRef();
	Added.Texture.Reset(&Texture);

	Added.LegacyKeyPerFormat.Reserve(SettingsPerFormatPerLayer.Num());
	for (TArray<FTextureBuildSettings>& SettingsPerLayer : SettingsPerFormatPerLayer)
	{
		Added.LegacyKeyPerFormat.Add(GetLegacyCacheKey(Texture, SettingsPerLayer));
	}

	Added.ResultPerFormat.Reserve(SettingsPerFormatPerLayer.Num());
	// Without the executor the texture build would compress the texture and store that.
	if (!CanCopy())
	{
		for (const FCacheKey& LegacyKey : Added.LegacyKeyPerFormat)
		{
			Added.ResultPerFormat.Add(WasLegacyKeyRequested(LegacyKey) ? ETextureCacheCopyResult::Failed : ETextureCacheCopyResult::NotRequested);
		}
		return;
	}

	Added.Formats.Reserve(SettingsPerFormatPerLayer.Num());
	for (TArray<FTextureBuildSettings>& SettingsPerLayer : SettingsPerFormatPerLayer)
	{
		FLegacyCacheCopyFormat& Format = Added.Formats.AddDefaulted_GetRef();
		Format.SettingsPerLayer = MoveTemp(SettingsPerLayer);
		// Asked first so that the caller is offered the key of every format, including the ones that cannot be copied.
		if (!WasLegacyKeyRequested(Added.LegacyKeyPerFormat[Added.ResultPerFormat.Num()]))
		{
			Added.ResultPerFormat.Add(ETextureCacheCopyResult::NotRequested);
			continue;
		}
		const TOptional<ETextureCacheCopyResult> Result = FetchLegacyCacheFormat(Texture, TexturePath, Format);
		Added.ResultPerFormat.Add(Result.Get(ETextureCacheCopyResult::Failed));
	}
}

void FTextureLegacyCacheCopier::CopyAddedTextures(
	ETextureCacheCopyOverwrite Overwrite,
	TFunctionRef<void (const UTexture& Texture, TConstArrayView<FCacheKey> LegacyKeyPerFormat, TConstArrayView<ETextureCacheCopyResult> ResultPerFormat)> OnTextureCopied)
{
	check(IsInGameThread());

	for (FLegacyCacheCopyTexture& Added : State->Textures)
	{
		UTexture& Texture = *Added.Texture;
		const FString TexturePath = Texture.GetPathName();
		for (int32 FormatIndex = 0; FormatIndex < Added.Formats.Num(); ++FormatIndex)
		{
			if (Added.Formats[FormatIndex].Legacy)
			{
				Added.ResultPerFormat[FormatIndex] = CopyLegacyCacheFormat(State->Executor, Texture, TexturePath, Added.Formats[FormatIndex], Overwrite);
			}
		}
		OnTextureCopied(Texture, Added.LegacyKeyPerFormat, Added.ResultPerFormat);
	}
	State->Textures.Reset();
}

/** Builds one format with the legacy build and with its build function, and compares the two. */
static ETextureBuildCompareResult CompareTextureBuildFormat(UTexture& Texture, const FString& TexturePath, TArrayView<FTextureBuildSettings> SettingsPerLayer)
{
	FUtf8SharedString Function;
	if (!TryFindTextureBuildFunction(Texture, SettingsPerLayer, Function))
	{
		return ETextureBuildCompareResult::Unsupported;
	}
	ITextureCompressorModule& Compressor = FModuleManager::LoadModuleChecked<ITextureCompressorModule>(TEXTURE_COMPRESSOR_MODULENAME);
	const ETextureCacheFlags BuildFlags = ETextureCacheFlags::ForceRebuild | ETextureCacheFlags::InlineMips;
	const FTextureBuildSettings& Settings = SettingsPerLayer[0];

	FTexturePlatformData LegacyPlatformData;
	FLoadedMips LegacyMips;
	{
		// A forced rebuild skips the cache. The build is allowed in DoWork because a cook builds there,
		// and only that build detects alpha for a texture source that has no stored color bounds.
		FTextureCacheDerivedDataWorker Worker(&Compressor, &LegacyPlatformData, &Texture, nullptr, SettingsPerLayer.GetData(), nullptr, nullptr, BuildFlags | ETextureCacheFlags::AllowAsyncBuild);
		Worker.DoWork();
		Worker.Finalize();
	}
	if (!LegacyMips.Load(LegacyPlatformData, TexturePath))
	{
		UE_LOGF(LogTexture, Warning, "Failed to build %ls (%ls) with the legacy build.", *TexturePath, *Settings.TextureFormatName.ToString());
		return ETextureBuildCompareResult::Failed;
	}

	FTexturePlatformData BuildPlatformData;
	FLoadedMips BuildMips;
	bool bFoundInCache = false;
	if (!RunTextureBuild(Texture, Settings, BuildFlags, BuildPlatformData, bFoundInCache) || !BuildMips.Load(BuildPlatformData, TexturePath))
	{
		UE_LOGF(LogTexture, Warning, "Failed to build %ls (%ls) with its build function.", *TexturePath, *Settings.TextureFormatName.ToString());
		return ETextureBuildCompareResult::Failed;
	}

	FString Difference;
	if (ArePlatformDataIdentical(LegacyPlatformData, LegacyMips, BuildPlatformData, BuildMips, Difference))
	{
		return ETextureBuildCompareResult::Identical;
	}

	// Build again to tell a difference between the two builds from an encoder that is not deterministic.
	FTexturePlatformData RepeatPlatformData;
	FLoadedMips RepeatMips;
	FString RepeatDifference;
	if (!RunTextureBuild(Texture, Settings, BuildFlags, RepeatPlatformData, bFoundInCache) || !RepeatMips.Load(RepeatPlatformData, TexturePath))
	{
		UE_LOGF(LogTexture, Warning, "Failed to build %ls (%ls) with its build function a second time.", *TexturePath, *Settings.TextureFormatName.ToString());
		return ETextureBuildCompareResult::Failed;
	}
	if (ArePlatformDataIdentical(BuildPlatformData, BuildMips, RepeatPlatformData, RepeatMips, RepeatDifference))
	{
		UE_LOGF(LogTexture, Display, "The legacy build and the build function built %ls (%ls) differently: %ls.", *TexturePath, *Settings.TextureFormatName.ToString(), *Difference);
		return ETextureBuildCompareResult::Different;
	}
	UE_LOGF(LogTexture, Display, "The build function built %ls (%ls) differently twice: %ls.", *TexturePath, *Settings.TextureFormatName.ToString(), *RepeatDifference);
	return ETextureBuildCompareResult::Nondeterministic;
}

/** The formats that a cook of one platform caches for a texture, and which of them to compare. */
struct FTextureBuildCompare
{
	UTexture* Texture = nullptr;
	const ITargetPlatform* TargetPlatform = nullptr;
	TArray<TArray<FTextureBuildSettings>> SettingsPerFormatPerLayer;
	TArray<FCacheKey> LegacyKeyPerFormat;
	TBitArray<> RequestedFormats;
};

void CompareTextureBuildConversion(
	TConstArrayView<UTexture*> Textures,
	TConstArrayView<const ITargetPlatform*> TargetPlatforms,
	TFunctionRef<bool (const FCacheKey& LegacyKey)> WasLegacyKeyRequested,
	TFunctionRef<void (const UTexture& Texture, const ITargetPlatform& TargetPlatform, TConstArrayView<FCacheKey> LegacyKeyPerFormat, TConstArrayView<ETextureBuildCompareResult> ResultPerFormat)> OnTextureCompared)
{
	check(IsInGameThread());

	// A build changes the legacy cache keys of the textures that share a composite texture with the built one,
	// so the formats to compare are chosen for every texture before any of them is built.
	TArray<FTextureBuildCompare> Compares;
	for (UTexture* Texture : Textures)
	{
		for (const ITargetPlatform* TargetPlatform : TargetPlatforms)
		{
			if (!Texture->CanBuildPlatformData(TargetPlatform))
			{
				continue;
			}
			FTextureBuildCompare& Compare = Compares.AddDefaulted_GetRef();
			Compare.Texture = Texture;
			Compare.TargetPlatform = TargetPlatform;
			GetCookedSettings(*Texture, *TargetPlatform, Compare.SettingsPerFormatPerLayer);
			for (TArray<FTextureBuildSettings>& SettingsPerLayer : Compare.SettingsPerFormatPerLayer)
			{
				const FCacheKey& LegacyKey = Compare.LegacyKeyPerFormat.Add_GetRef(GetLegacyCacheKey(*Texture, SettingsPerLayer));
				Compare.RequestedFormats.Add(WasLegacyKeyRequested(LegacyKey));
			}
		}
	}

	TArray<ETextureBuildCompareResult> ResultPerFormat;
	for (FTextureBuildCompare& Compare : Compares)
	{
		const FString TexturePath = Compare.Texture->GetPathName();
		ResultPerFormat.Reset(Compare.SettingsPerFormatPerLayer.Num());
		for (int32 FormatIndex = 0; FormatIndex < Compare.SettingsPerFormatPerLayer.Num(); ++FormatIndex)
		{
			ResultPerFormat.Add(Compare.RequestedFormats[FormatIndex]
				? CompareTextureBuildFormat(*Compare.Texture, TexturePath, Compare.SettingsPerFormatPerLayer[FormatIndex])
				: ETextureBuildCompareResult::NotRequested);
		}
		OnTextureCompared(*Compare.Texture, *Compare.TargetPlatform, Compare.LegacyKeyPerFormat, ResultPerFormat);
	}
}

} // UE::TextureDerivedData

#endif // WITH_EDITOR
