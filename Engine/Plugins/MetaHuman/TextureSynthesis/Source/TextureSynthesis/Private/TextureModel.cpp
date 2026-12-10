// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TextureModel.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Hash/Blake3.h"
#include "IImageWrapperModule.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Stylization/FNv1Reprojection.h"
#include "HeadLayout.h"
#include "Baking/HeadLightingCache.h"
#include "LinearModel.h"
#include "Stylization/LipCoverage.h"
#include "PickerSlices.h"
#include "ProcessConfig.h"
#include "RenderingThread.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "ResourceSource.h"
#include "SkinColor.h"
#include "StylizedTextureSynthesisTypes.h"
#include "StructUtils/StructView.h"
#include "Stylization/TextureRequest.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Tasks/Task.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisConfigPrivate.h"
#include "TextureSynthesisGPUImage.h"
#include "TextureSynthesisGPUImagePrivate.h"
#include "TextureSynthesisLog.h"
#include "Tests/TextureSynthesisTestHooks.h"

#include <atomic>

namespace UE::TextureSynthesis
{
namespace TextureModelPrivate
{
using FCachePtr = TSharedPtr<const UE::TextureSynthesis::Baking::FHeadLightingCache>;
using FStaticPtr = TSharedPtr<const UE::TextureSynthesis::Stylization::FStylizationStaticGPUData>;

/** The model picker image inside the linear model folder (the app's colormap_ui.png); the skin palette is built from it. */
const TCHAR* const ModelPickerFileName = TEXT("model_picker.png");
/** The stored layout signatures, Resources/HeadLayouts/<name>.txt. */
const TCHAR* const SignatureFileNames[] = {TEXT("FNv1.txt"), TEXT("FNv2.txt")};

int32 LayoutSlot(EHeadLayout Layout)
{
	return Layout == EHeadLayout::FNv2 ? 1 : 0;
}

EHeadLayout ToHeadLayout(EDetectedHeadLayout Layout)
{
	switch (Layout)
	{
	case EDetectedHeadLayout::FNv1:
		return EHeadLayout::FNv1;
	case EDetectedHeadLayout::FNv2:
		return EHeadLayout::FNv2;
	default:
		return EHeadLayout::Auto;
	}
}

bool Fail(const FString& Message, FString& OutError)
{
	OutError = Message;
	return false;
}

/** The name of a model object in the log lines: its owner's name (the character), or "unnamed". */
const TCHAR* LogNameOf(const FString& LogName)
{
	return LogName.IsEmpty() ? TEXT("unnamed") : *LogName;
}

double ToMiB(int64 Bytes)
{
	return static_cast<double>(Bytes) / (1024.0 * 1024.0);
}

/**
 * Logs the error that a public call of FTextureModel returns, once per call, with the object's name and the reason. The
 * callers decide the severity (a host logs its own warning), so the line is Log.
 */
class FErrorLogScope
{
public:
	FErrorLogScope(const TCHAR* InCall, const FString& InLogName, const FString& InError)
		: Call(InCall)
		, LogName(InLogName)
		, Error(InError)
		, ErrorBefore(InError)
	{
	}

	~FErrorLogScope()
	{
		if (!Error.IsEmpty() && Error != ErrorBefore)
		{
			UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': %ls failed: %ls", LogNameOf(LogName), Call, *Error);
		}
	}

private:
	const TCHAR* Call;
	const FString& LogName;
	const FString& Error;
	FString ErrorBefore;
};

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
std::atomic<bool> bImageWrapperHiddenForTests{false};
#endif

/**
 * The image module, which the module TextureSynthesis loads at startup. Looked up, not loaded: a load is refused off the
 * game thread, and Load may run on any thread. Null with a message when it is not loaded.
 */
IImageWrapperModule* FindImageWrapperModule(FString& OutError)
{
	IImageWrapperModule* Module = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
	if (bImageWrapperHiddenForTests.load())
	{
		Module = nullptr;
	}
#endif
	if (!Module)
	{
		OutError = TEXT("The module ImageWrapper is not loaded, and a thread other than the game thread cannot load it. Load it on the game thread first (the module TextureSynthesis does at startup).");
	}
	return Module;
}

bool DecodeImage(const IResourceSource& Source, const FString& Path, FImage& OutImage, FString& OutError)
{
	TArray<uint8> Buffer;
	FString Error;
	if (!Source.Read(Path, Buffer, Error))
	{
		return Fail(Error, OutError);
	}
	IImageWrapperModule* ImageWrapper = FindImageWrapperModule(Error);
	if (!ImageWrapper)
	{
		return Fail(FString::Printf(TEXT("Cannot decode %s: %s"), *Source.DescribeFile(Path), *Error), OutError);
	}
	if (!ImageWrapper->DecompressImage(Buffer.GetData(), Buffer.Num(), OutImage))
	{
		return Fail(FString::Printf(TEXT("Cannot decode %s"), *Source.DescribeFile(Path)), OutError);
	}
	return true;
}

bool IsFinite(const FVector3f& Value)
{
	return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
}

bool IsFinite(const FVector2f& Value)
{
	return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y);
}

template <typename T>
bool BytesEqual(TConstArrayView<T> A, TConstArrayView<T> B)
{
	return A.Num() == B.Num() && (A.Num() == 0 || FMemory::Memcmp(A.GetData(), B.GetData(), A.Num() * sizeof(T)) == 0);
}

/** A position as its three bit patterns, with -0 taken as +0, so that bit-equal positions are one vertex. */
struct FPositionKey
{
	uint32 Bits[3] = {0, 0, 0};

	explicit FPositionKey(const FVector3f& Position)
	{
		const float Values[3] = {Position.X, Position.Y, Position.Z};
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const float Value = Values[Axis] == 0.0f ? 0.0f : Values[Axis];
			FMemory::Memcpy(&Bits[Axis], &Value, sizeof(float));
		}
	}

	bool operator==(const FPositionKey& Other) const
	{
		return Bits[0] == Other.Bits[0] && Bits[1] == Other.Bits[1] && Bits[2] == Other.Bits[2];
	}

	friend uint32 GetTypeHash(const FPositionKey& Key)
	{
		return HashCombineFast(HashCombineFast(Key.Bits[0], Key.Bits[1]), Key.Bits[2]);
	}
};

/**
 * Area-weighted vertex normals of a triangle soup, pointing out of the head. Corners with bit-equal positions are one
 * vertex. Each triangle adds (P1 - P0) x (P2 - P0), whose length is twice its area, to each of its corners' vertices, in
 * triangle order and in double; each vertex normal is the normalized sum, and each corner takes the normal of its vertex.
 *
 * The cross product points out of the head for a counterclockwise triangle order (an OBJ file) and into the head for the
 * clockwise order of Unreal's index buffers. The function therefore decides the common sign from the mesh: the sum over
 * the triangles of Cross . (P0 - Center), six times the signed volume that the surface encloses about the center of its
 * bounding box, is positive when the cross products point outward. A negative sum flips every normal. The head is open
 * at the neck; the sign of the volume is still clear, because the center lies inside the head.
 */
bool ComputeAreaWeightedNormals(TConstArrayView<FVector3f> Positions, TArray<FVector3f>& OutNormals, FString& OutError)
{
	TMap<FPositionKey, int32> VertexOf;
	VertexOf.Reserve(Positions.Num() / 2);
	TArray<int32> CornerVertex;
	CornerVertex.SetNumUninitialized(Positions.Num());
	FVector3d BoundsMin(TNumericLimits<double>::Max());
	FVector3d BoundsMax(TNumericLimits<double>::Lowest());
	for (int32 Corner = 0; Corner < Positions.Num(); ++Corner)
	{
		CornerVertex[Corner] = VertexOf.FindOrAdd(FPositionKey(Positions[Corner]), VertexOf.Num());
		const FVector3d Position(Positions[Corner]);
		BoundsMin = BoundsMin.ComponentMin(Position);
		BoundsMax = BoundsMax.ComponentMax(Position);
	}
	const FVector3d Center = (BoundsMin + BoundsMax) * 0.5;
	TArray<FVector3d> Sums;
	Sums.SetNumZeroed(VertexOf.Num());
	double SignedVolume6 = 0.0;
	for (int32 Corner = 0; Corner < Positions.Num(); Corner += 3)
	{
		const FVector3d P0(Positions[Corner]);
		const FVector3d Cross = (FVector3d(Positions[Corner + 1]) - P0).Cross(FVector3d(Positions[Corner + 2]) - P0);
		SignedVolume6 += Cross.Dot(P0 - Center);
		for (int32 Offset = 0; Offset < 3; ++Offset)
		{
			Sums[CornerVertex[Corner + Offset]] += Cross;
		}
	}
	if (!FMath::IsFinite(SignedVolume6) || SignedVolume6 == 0.0)
	{
		return Fail(TEXT("The triangles of the head enclose no volume, so the outward side of its normals is not defined."), OutError);
	}
	const bool bFlip = SignedVolume6 < 0.0;
	OutNormals.SetNumUninitialized(Positions.Num());
	for (int32 Corner = 0; Corner < Positions.Num(); ++Corner)
	{
		const FVector3d& Sum = Sums[CornerVertex[Corner]];
		const double Length = Sum.Size();
		if (!(Length > 0.0) || !FMath::IsFinite(Length))
		{
			return Fail(FString::Printf(TEXT("The vertex of corner %d of the head has no triangle area to compute a normal from."), Corner), OutError);
		}
		const FVector3f Normal(Sum / Length);
		OutNormals[Corner] = bFlip ? -Normal : Normal;
	}
	return true;
}

/** Checks the corner arrays of a view. bWithUVs: the UVs must be present and finite. */
bool ValidateView(const FHeadMeshView& Mesh, bool bWithUVs, FString& OutError)
{
	const int32 Corners = Mesh.Positions.Num();
	if (Corners == 0 || Corners % 3 != 0)
	{
		return Fail(FString::Printf(TEXT("The head mesh needs three positions per triangle; it has %d positions."), Corners), OutError);
	}
	if (bWithUVs && Mesh.UVs.Num() != Corners)
	{
		return Fail(FString::Printf(TEXT("The head mesh has %d positions and %d UVs; it needs one UV per corner."), Corners, Mesh.UVs.Num()), OutError);
	}
	for (int32 Corner = 0; Corner < Corners; ++Corner)
	{
		if (!IsFinite(Mesh.Positions[Corner]))
		{
			return Fail(FString::Printf(TEXT("Position %d of the head mesh is not finite."), Corner), OutError);
		}
		if (bWithUVs && !IsFinite(Mesh.UVs[Corner]))
		{
			return Fail(FString::Printf(TEXT("UV %d of the head mesh is not finite."), Corner), OutError);
		}
	}
	return true;
}

void AddSteps(TArray<FSynthesisStep>& Out, const TArray<UE::TextureSynthesis::Baking::FGPUStepTiming>& Steps)
{
	for (const UE::TextureSynthesis::Baking::FGPUStepTiming& Step : Steps)
	{
		Out.Add(FSynthesisStep{Step.Name, Step.CPUSeconds, Step.GPUSeconds, Step.bCached});
	}
}

/** The lip coverage decoded from a source other than the default one, kept while the source lives and is current. */
struct FCachedLipCoverage
{
	TWeakPtr<const IResourceSource> Source;
	TSharedPtr<const UE::TextureSynthesis::Stylization::FLipCoverage> Coverage;
};

/**
 * Keyed by the source's address. An entry whose source is gone or replaced is never returned, so a new source at a reused
 * address does not see it. Guarded by LipCoveragesLock.
 */
TMap<const IResourceSource*, FCachedLipCoverage>& LipCoverages()
{
	static TMap<const IResourceSource*, FCachedLipCoverage> Coverages;
	return Coverages;
}

/** Guards LipCoverages. Constant-initialized, so it outlives the tasks at exit; never re-entered. */
UE::FMutex LipCoveragesLock;

/** Removes the entries whose source is gone or no longer current. Called with LipCoveragesLock held. */
void RemoveStaleLipCoverages()
{
	for (auto It = LipCoverages().CreateIterator(); It; ++It)
	{
		const TSharedPtr<const IResourceSource> Source = It.Value().Source.Pin();
		if (!Source.IsValid() || !Source->IsCurrent())
		{
			It.RemoveCurrent();
		}
	}
}

/**
 * The lip coverage of Source's lip mask. The default source shares the coverage that the process loads once; any other
 * source reads its own mask, so that a Load never needs the default source, which only the game thread can resolve. That
 * coverage is decoded once per source (about 65 ms and two 1024 x 1024 float images), not once per Load.
 */
TSharedPtr<const UE::TextureSynthesis::Stylization::FLipCoverage> GetLipCoverage(const TSharedRef<const IResourceSource>& Source, FString& OutError)
{
	using namespace UE::TextureSynthesis::Stylization;
	if (Source == ConfigPrivate::FindResolvedDefaultSource())
	{
		return GetDefaultLipCoverage(OutError);
	}
	{
		UE::TUniqueLock ScopeLock(LipCoveragesLock);
		RemoveStaleLipCoverages();
		if (const FCachedLipCoverage* Found = LipCoverages().Find(&Source.Get()))
		{
			return Found->Coverage;
		}
	}
	// Decoded outside the lock: two Loads of one new source may both decode it, and the later result is kept.
	const TSharedRef<FLipCoverage> Coverage = MakeShared<FLipCoverage>();
	if (!LoadLipCoverage(*Source, DefaultLipMaskDirectory(), *Coverage, OutError))
	{
		return nullptr;
	}
	UE::TUniqueLock ScopeLock(LipCoveragesLock);
	LipCoverages().Add(&Source.Get(), FCachedLipCoverage{Source.ToWeakPtr(), Coverage});
	return Coverage;
}

/** The live model objects, for the console command. Guarded by LiveModelsLock, because Load may run on any thread. */
TArray<FTextureModel*>& LiveModels()
{
	static TArray<FTextureModel*> Models;
	return Models;
}

/**
 * The live objects that the console command asked to reload their config, guarded by LiveModelsLock. The command only
 * marks them: an object may be in Load or PrepareLayout on a worker, or be destroyed by it, so only its own next
 * game-thread call (ReloadConfig, BakeHeadMaps, GetTexture, StartTexture) runs the reload (ConsumeForcedReload).
 */
TSet<const FTextureModel*>& PendingForcedReloads()
{
	static TSet<const FTextureModel*> Models;
	return Models;
}

/** Guards LiveModels and PendingForcedReloads. Never re-entered. */
UE::FMutex LiveModelsLock;

/** True once after the console command marked Model: the caller then reloads the config with bForce. */
bool ConsumeForcedReload(const FTextureModel* Model)
{
	UE::TUniqueLock ScopeLock(LiveModelsLock);
	return PendingForcedReloads().Remove(Model) > 0;
}

#if !UE_BUILD_SHIPPING
void ReloadAllConfigs()
{
	// The lighting presets are shared by the model objects of the process. The command drops them, so that a layout
	// that is loaded after it reads the preset files again.
	ClearLayoutLightingPresets();
	int32 Count = 0;
	{
		UE::TUniqueLock ScopeLock(LiveModelsLock);
		for (const FTextureModel* Model : LiveModels())
		{
			PendingForcedReloads().Add(Model);
		}
		Count = LiveModels().Num();
	}
	UE_LOGF(LogTextureSynthesis, Display, "TextureSynthesis.ReloadConfig: %d texture model objects read their config again on their next request, bake or ReloadConfig call.", Count);
}
#endif

/** A source that passes every call to a source it does not own, which outlives it (FTextureModel::ValidateModelSource). */
class FBorrowedResourceSource final : public IResourceSource
{
public:
	explicit FBorrowedResourceSource(const IResourceSource& InInner)
		: Inner(InInner)
	{
	}

	virtual bool Exists(const FString& RelativePath) const override
	{
		return Inner.Exists(RelativePath);
	}

	virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override
	{
		return Inner.Read(RelativePath, OutBytes, OutError);
	}

	virtual TUniquePtr<IResourceReadRequest> StartRead(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError, FResourceReadCompleted OnCompleted) const override
	{
		return Inner.StartRead(RelativePath, OutBytes, OutError, MoveTemp(OnCompleted));
	}

	virtual FString GetDescription() const override
	{
		return Inner.GetDescription();
	}

	virtual FString DescribeFile(const FString& RelativePath) const override
	{
		return Inner.DescribeFile(RelativePath);
	}

	virtual FString GetLocalFilePath(const FString& RelativePath) const override
	{
		return Inner.GetLocalFilePath(RelativePath);
	}

	virtual bool IsCurrent() const override
	{
		return Inner.IsCurrent();
	}

	virtual bool GetFilePaths(TArray<FString>& OutPaths, FString& OutError) const override
	{
		return Inner.GetFilePaths(OutPaths, OutError);
	}

private:
	const IResourceSource& Inner;
};

/** A source that passes every call to another one and records the paths that were read (FTextureModel::ValidateModelSource). */
class FRecordingResourceSource final : public IResourceSource
{
public:
	explicit FRecordingResourceSource(const TSharedRef<const IResourceSource>& InInner)
		: Inner(InInner)
	{
	}

	virtual bool Exists(const FString& RelativePath) const override
	{
		return Inner->Exists(RelativePath);
	}

	virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override
	{
		{
			UE::TUniqueLock ScopeLock(Lock);
			Files.Add(RelativePath);
		}
		return Inner->Read(RelativePath, OutBytes, OutError);
	}

	virtual TUniquePtr<IResourceReadRequest> StartRead(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError, FResourceReadCompleted OnCompleted) const override
	{
		{
			UE::TUniqueLock ScopeLock(Lock);
			Files.Add(RelativePath);
		}
		return Inner->StartRead(RelativePath, OutBytes, OutError, MoveTemp(OnCompleted));
	}

	virtual FString GetDescription() const override
	{
		return Inner->GetDescription();
	}

	virtual FString DescribeFile(const FString& RelativePath) const override
	{
		return Inner->DescribeFile(RelativePath);
	}

	virtual FString GetLocalFilePath(const FString& RelativePath) const override
	{
		return Inner->GetLocalFilePath(RelativePath);
	}

	virtual bool IsCurrent() const override
	{
		return Inner->IsCurrent();
	}

	virtual bool GetFilePaths(TArray<FString>& OutPaths, FString& OutError) const override
	{
		return Inner->GetFilePaths(OutPaths, OutError);
	}

	TArray<FString> GetFiles() const
	{
		UE::TUniqueLock ScopeLock(Lock);
		TArray<FString> Sorted = Files.Array();
		Sorted.Sort();
		return Sorted;
	}

private:
	TSharedRef<const IResourceSource> Inner;
	mutable UE::FMutex Lock;
	mutable TSet<FString> Files;
};

#if !UE_BUILD_SHIPPING
FAutoConsoleCommand ReloadConfigCommand(TEXT("TextureSynthesis.ReloadConfig"),
	TEXT("Makes every loaded texture model read its process config file again on its next request, bake or ReloadConfig call, and drop what the changed sections feed. Also drops the lighting presets that the process shares."),
	FConsoleCommandDelegate::CreateStatic(&ReloadAllConfigs));
#endif
}

/** Everything the model section of the config feeds. Built completely before it replaces the previous one. */
struct FModelData
{
	FLinearModel LinearModel;
	FSkinPalette Palette;
	FSkinToneMask Mask;
	FPickerSpace SkinSpace;
	FPickerSpace LipSpace;

	bool Load(const FProcessConfig& Config, FString& OutError)
	{
		using namespace TextureModelPrivate;
		const IResourceSource& Source = *Config.ResourceSource;
		FString Error;
		if (!LinearModel.Init(Source, Config.Model.LinearModelDirectory, Error, Config.Model.LinearModelThreads))
		{
			return Fail(FString::Printf(TEXT("Linear model %s: %s"), *Source.DescribeFile(Config.Model.LinearModelDirectory), *Error), OutError);
		}
		// The skin palette: the distinct colors of the model picker image (skin_colour.py DistinctColourPalette).
		FImage Picker;
		const FString PickerPath = CombineResourcePath(Config.Model.LinearModelDirectory, ModelPickerFileName);
		const FString PickerFile = Source.DescribeFile(PickerPath);
		if (!DecodeImage(Source, PickerPath, Picker, OutError))
		{
			return false;
		}
		if (Picker.Format != ERawImageFormat::BGRA8 || Picker.NumSlices != 1)
		{
			return Fail(FString::Printf(TEXT("%s must decode to one 8-bit RGB image."), *PickerFile), OutError);
		}
		const TArrayView64<FColor> PickerPixels = Picker.AsBGRA8();
		TArray<uint8> PickerRGB8;
		PickerRGB8.SetNumUninitialized(static_cast<int32>(PickerPixels.Num() * 3));
		for (int64 Index = 0; Index < PickerPixels.Num(); ++Index)
		{
			PickerRGB8[Index * 3] = PickerPixels[Index].R;
			PickerRGB8[Index * 3 + 1] = PickerPixels[Index].G;
			PickerRGB8[Index * 3 + 2] = PickerPixels[Index].B;
		}
		if (!BuildSkinPalette(PickerRGB8, Picker.SizeX, Picker.SizeY, Palette, Error))
		{
			return Fail(FString::Printf(TEXT("Skin palette from %s: %s"), *PickerFile, *Error), OutError);
		}
		// The skin tone mask: 16-bit coverage, reduced to the model size (assets.py load_skin_tone_mask).
		FImage MaskImage;
		const FString MaskFile = Source.DescribeFile(Config.Model.SkinToneMaskFile);
		if (!DecodeImage(Source, Config.Model.SkinToneMaskFile, MaskImage, OutError))
		{
			return false;
		}
		if (MaskImage.Format != ERawImageFormat::G16 || MaskImage.NumSlices != 1)
		{
			return Fail(FString::Printf(TEXT("%s must decode to one 16-bit gray image."), *MaskFile), OutError);
		}
		const TArrayView64<uint16> MaskValues = MaskImage.AsG16();
		if (!BuildSkinToneMask(TConstArrayView<uint16>(MaskValues.GetData(), static_cast<int32>(MaskValues.Num())), MaskImage.SizeX, MaskImage.SizeY, Mask, Error))
		{
			return Fail(FString::Printf(TEXT("Skin tone mask %s: %s"), *MaskFile, *Error), OutError);
		}
		if (Mask.Width != LinearModel.GetTextureSize() || Mask.Height != LinearModel.GetTextureSize())
		{
			return Fail(FString::Printf(TEXT("The skin tone mask is %d x %d; the model synthesizes %d x %d."), Mask.Width, Mask.Height, LinearModel.GetTextureSize(),
				LinearModel.GetTextureSize()), OutError);
		}
		if (!LoadPickerSpaces(Source, Config.Model.PickerSpacesFile, SkinSpace, LipSpace, Error))
		{
			return Fail(FString::Printf(TEXT("Picker spaces %s: %s"), *Source.DescribeFile(Config.Model.PickerSpacesFile), *Error), OutError);
		}
		return true;
	}
};

/** The lighting preset and the GPU data of one layout, loaded when a head of that layout is set. */
struct FLayoutResources
{
	bool bLoaded = false;
	/** The preset, its kernels and its identity; shared with the other model objects of the process. */
	TSharedPtr<const FLayoutLightingPreset> Lighting;
	TSharedPtr<const UE::TextureSynthesis::Stylization::FFNv1SamplingMap> Map;
	TextureModelPrivate::FStaticPtr Static;
};

namespace TextureModelPrivate
{
/** Changes whenever the head maps of a model object become old, so that a request that baked for an older head does not install its maps. */
std::atomic<uint32> GHeadGeneration{0};

/** Numbers the texture requests of the process, so that the log lines of one request can be found together. */
std::atomic<uint32> GNextRequestId{0};

/** Numbers the model objects and their loads, unique in the process, so that a request is matched to its object and load without comparing addresses. */
std::atomic<uint64> GNextModelId{0};

uint64 MakeModelId()
{
	return ++GNextModelId;
}

/** Everything a bake reads, owned, so that the bake can run on any thread. */
struct FBakeJob
{
	UE::TextureSynthesis::Baking::FAOBakeMesh Mesh;
	UE::TextureSynthesis::Baking::FHeadBakeSettings Settings;
	TSharedPtr<const FLayoutLightingPreset> Lighting;
	FIntPoint AtlasSize = FIntPoint::ZeroValue;
	bool bPerStepDiagnostics = false;
	/** For the log: the model object's name, the layout, and the request that runs the bake (0 for BakeHeadMaps). */
	FString LogName;
	EHeadLayout Layout = EHeadLayout::Auto;
	uint32 RequestId = 0;
};

/** Bakes the head maps of Job. Runs on any thread: on the game thread its graphs block, elsewhere they read back asynchronously. */
bool RunBake(const FBakeJob& Job, FCachePtr& OutCache, FSynthesisTimings& OutTimings, FString& OutError)
{
	const double Start = FPlatformTime::Seconds();
	const FString RequestText = Job.RequestId != 0 ? FString::Printf(TEXT(" for request #%u"), Job.RequestId) : FString();
	UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': head maps bake start%ls (%ls layout, atlas %dx%d, %d triangles)", LogNameOf(Job.LogName), *RequestText,
		LexToString(Job.Layout), Job.AtlasSize.X, Job.AtlasSize.Y, Job.Mesh.Positions.Num() / 3);
	// The lighting has a sun in front of and above the face. The bake uses the head as the caller gave it, so the
	// head must have the axes that FHeadMeshView states: Z up, face along +Y.
	UE::TextureSynthesis::Baking::FHeadLightingCacheOptions Options;
	Options.bPerStepDiagnostics = Job.bPerStepDiagnostics;
	Options.PresetIdentity = Job.Lighting->Identity;
	Options.PresetImages = Job.Lighting->GPUImages;
	FCachePtr NewCache;
	FString Error;
	if (!UE::TextureSynthesis::Baking::BakeHeadLightingCache(Job.Mesh, Job.Settings, Job.Lighting->Settings, Job.AtlasSize, Options, NewCache, Error))
	{
		return Fail(FString::Printf(TEXT("Head maps bake: %s"), *Error), OutError);
	}
	OutCache = NewCache;
	OutTimings = FSynthesisTimings();
	OutTimings.bPerStepDiagnostics = Job.bPerStepDiagnostics;
	AddSteps(OutTimings.Steps, NewCache->Steps);
	OutTimings.TotalSeconds = FPlatformTime::Seconds() - Start;
	UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': head maps baked%ls in %.1f ms (%ls layout, atlas %dx%d, %.1f MiB on the GPU)", LogNameOf(Job.LogName), *RequestText,
		OutTimings.TotalSeconds * 1000.0, LexToString(Job.Layout), Job.AtlasSize.X, Job.AtlasSize.Y, ToMiB(NewCache->GPUBytes));
	if (NewCache->SizeMeasures.Guard == UE::TextureSynthesis::Baking::ESizeGuardResult::Warn)
	{
		UE_LOGF(LogTextureSynthesis, Warning, "%ls", *NewCache->SizeMeasures.GuardMessage);
	}
	return true;
}

/**
 * One texture request: what FTextureModel took from its state on the game thread, and what the request produces. The
 * request reads nothing else, so it can run on a task while the model object changes or goes away.
 */
struct FRequestJob
{
	~FRequestJob()
	{
		UE::TextureSynthesis::GPUImagePrivate::ReleaseOnRenderThread(MoveTemp(OutputTexture));
	}

	/** GNextRequestId's number of the request, for the log. */
	uint32 RequestId = 0;
	FString LogName;
	double StartSeconds = 0.0;
	FSynthesizeParams Params;
	EHeadLayout Layout = EHeadLayout::Auto;
	TSharedPtr<const FModelData> Model;
	UE::TextureSynthesis::Stylization::FStylizationPipelineSettings Settings;
	UE::TextureSynthesis::Stylization::FTextureRequestLayout RequestLayout;
	bool bPerStepDiagnostics = false;
	FStaticPtr Static;
	/** The current head maps, or a bake to run first when they are old. */
	FCachePtr Cache;
	TOptional<FBakeJob> Bake;
	uint32 HeadGeneration = 0;

	/** The pixels: the caller's buffer (GetTexture), or Image (StartTexture); none when bKeepOnGPU. */
	TArrayView<FColor> Output;
	FImage Image;
	/** Set by StartTexture: the output stays in OutputTexture, which the request sets. */
	bool bKeepOnGPU = false;
	TRefCountPtr<IPooledRenderTarget> OutputTexture;
	FSynthesisTimings Timings;
	FCachePtr BakedCache;
	FSynthesisTimings BakeTimings;
	FTextureRequestReport Report;
	TArray<FColor> SynthesisBGRA;
	TArray<float> SynthesisUnit;
	TArray<uint8> InputRGB8;
	FString Error;
	bool bSucceeded = false;
	/** GRequestCancelEpoch when the request started; a later CancelRequestsInFlight changes it, and the request stops. */
	uint32 CancelEpoch = 0;
};

/** Changes with every FTextureModel::CancelRequestsInFlight. */
std::atomic<uint32> GRequestCancelEpoch{0};

/** Set before the engine exits or the module shuts down: StartTexture then refuses new requests. */
std::atomic<bool> bRequestsStopped{false};

/** The tasks of the requests of StartTexture, so that a shutdown waits for them. Pruned of completed tasks on every add. */
struct FRequestsInFlight
{
	UE::FMutex Mutex;
	TArray<UE::Tasks::FTask> Tasks;
};

FRequestsInFlight& RequestsInFlight()
{
	static FRequestsInFlight Requests;
	return Requests;
}

void TrackRequest(const UE::Tasks::FTask& Task)
{
	FRequestsInFlight& Requests = RequestsInFlight();
	UE::TUniqueLock Lock(Requests.Mutex);
	Requests.Tasks.RemoveAllSwap([](const UE::Tasks::FTask& Tracked)
	{
		return Tracked.IsCompleted();
	});
	Requests.Tasks.Add(Task);
}

/** True, with the request's error set, when a CancelRequestsInFlight came after the request started. Step names where it stopped. */
bool IsCanceled(FRequestJob& Job, const TCHAR* Step)
{
	if (Job.CancelEpoch == GRequestCancelEpoch.load())
	{
		return false;
	}
	Job.Error = FString::Printf(TEXT("The texture request was canceled before %s (the engine exits or the module shuts down)."), Step);
	return true;
}

/** Runs a request: the bake when the head maps are old, the CPU steps and the GPU chain. Runs on any thread, like RunBake. */
bool RunRequest(FRequestJob& Job)
{
	FSynthesisTimings& Timings = Job.Timings;
	const FSynthesizeParams& Params = Job.Params;
	const FModelData& Model = *Job.Model;
	FString Error;

	// The head maps: baked now when they are old, otherwise reused.
	FTextureRequestReport& Report = Job.Report;
	Report.bBakedHeadMaps = Job.Bake.IsSet();
	if (IsCanceled(Job, Report.bBakedHeadMaps ? TEXT("the head maps bake") : TEXT("the CPU steps")))
	{
		return false;
	}
	if (Report.bBakedHeadMaps)
	{
		if (!RunBake(*Job.Bake, Job.BakedCache, Job.BakeTimings, Error))
		{
			return Fail(Error, Job.Error);
		}
		Job.Cache = Job.BakedCache;
		Timings.Steps.Add(FSynthesisStep{TEXT("Head maps bake (steps in the bake timings)"), 0.0, Job.BakeTimings.TotalSeconds, false});
	}
	else
	{
		Timings.Steps.Add(FSynthesisStep{TEXT("Head maps"), 0.0, 0.0, true});
	}
	double StepStart = FPlatformTime::Seconds();
	const auto CPUStep = [&Timings, &StepStart](const TCHAR* Name)
	{
		const double Now = FPlatformTime::Seconds();
		Timings.Steps.Add(FSynthesisStep{Name, Now - StepStart, 0.0, false});
		StepStart = Now;
	};

	// Skin color: nearest color of the model picker palette by CIEDE2000 (skin_colour.py DistinctColourPalette.match).
	const FSkinProjection Projection = ProjectSkinColor(Model.Palette, Params.SkinColor);
	if (Projection.PaletteIndex == INDEX_NONE)
	{
		return Fail(TEXT("The skin palette is empty."), Job.Error);
	}
	CPUStep(TEXT("Skin color projection"));

	// The skin tone coordinates v_ui from the palette color's picker position (linear_synthesis.py picker_coefficients), then the synthesis.
	FVector2f VUi;
	if (!FLinearModel::PickerToVUi(Projection.XExact, Projection.YExact, VUi))
	{
		return Fail(FString::Printf(TEXT("The picker position (%g, %g) of the nearest skin color is outside 0 to 1."), Projection.XExact, Projection.YExact), Job.Error);
	}
	const int32 SynthesisSize = Model.LinearModel.GetTextureSize();
	Job.SynthesisBGRA.SetNumUninitialized(SynthesisSize * SynthesisSize);
	// Unlocked: FLinearModel only reads its model after Init, so requests sharing it synthesize concurrently.
	if (!Model.LinearModel.SynthesizeAlbedo(Params.HFIndex, VUi, Job.SynthesisBGRA, Error))
	{
		return Fail(FString::Printf(TEXT("Linear synthesis: %s"), *Error), Job.Error);
	}
	CPUStep(TEXT("Linear synthesis"));

	// The skin color offset works on the 8-bit synthesis divided by 255.
	FLinearModel::BGRAToUnitRGB(Job.SynthesisBGRA, Job.SynthesisUnit);
	CPUStep(TEXT("Input conversion to unit RGB"));

	// Per-channel offset so that the upper-face mean equals the requested color (skin_colour.py SkinToneMeasurement.correct).
	FSkinOffsetReport Offset;
	if (!ApplySkinColorOffset(Model.Mask, Job.SynthesisUnit, Params.SkinColor, Job.InputRGB8, Offset, Error))
	{
		return Fail(FString::Printf(TEXT("Skin color offset to (%d, %d, %d): %s"), Params.SkinColor.R, Params.SkinColor.G, Params.SkinColor.B, *Error), Job.Error);
	}
	CPUStep(TEXT("Skin color offset"));

	Report.HFIndex = Params.HFIndex;
	Report.SkinColor = FColor(Params.SkinColor.R, Params.SkinColor.G, Params.SkinColor.B, 255);
	Report.LipColor = FColor(Params.LipColor.R, Params.LipColor.G, Params.LipColor.B, 255);
	Report.NearestModelColor = Projection.NearestColor;
	Report.DeltaE00 = Projection.DeltaE00;
	Report.PickerX = Projection.XExact;
	Report.PickerY = Projection.YExact;
	Report.VUi = VUi;
	Report.Offset = FVector3d(Offset.Offset[0], Offset.Offset[1], Offset.Offset[2]);
	Report.Residual = FVector3d(Offset.Residual[0], Offset.Residual[1], Offset.Residual[2]);
	Report.ClippedFraction = FVector3d(Offset.ClippedFraction[0], Offset.ClippedFraction[1], Offset.ClippedFraction[2]);
	Report.Layout = Job.Layout;

	if (IsCanceled(Job, TEXT("the GPU chain")))
	{
		return false;
	}
	// The GPU chain on the cached head maps.
	UE::TextureSynthesis::Stylization::FTextureRequestOptions Options;
	Options.bPerStepDiagnostics = Job.bPerStepDiagnostics;
	Options.bOutputToTexture = Job.bKeepOnGPU;
	UE::TextureSynthesis::Stylization::FTextureRequestResult Result;
	if (!UE::TextureSynthesis::Stylization::RunTextureRequestGPU(Job.InputRGB8, Job.Settings, *Job.Static, *Job.Cache, Job.RequestLayout, Options, Job.Output, Result, Error))
	{
		return Fail(FString::Printf(TEXT("GPU request: %s"), *Error), Job.Error);
	}
	Job.OutputTexture = MoveTemp(Result.OutputTexture);
	AddSteps(Timings.Steps, Result.Steps);
	Timings.bPerStepDiagnostics = Options.bPerStepDiagnostics;
	Timings.TotalSeconds = FPlatformTime::Seconds() - Job.StartSeconds;
	Job.bSucceeded = true;
	return true;
}

/**
 * The kind tag of FTextureRequestTaskImpl: its address is private to this file, so no other kind can claim it. Not const:
 * the linker may fold identical read-only constants into one address (MSVC /Gw with /OPT:ICF), but never writable data.
 */
uint8 StylizedRequestKind = 0;

/** A request of StartTexture: the job and the task that runs it. */
class FTextureRequestTaskImpl final : public FTextureRequestTask
{
public:
	FTextureRequestTaskImpl()
		: FTextureRequestTask(&StylizedRequestKind)
	{
	}

	TSharedPtr<FRequestJob> Job;
	UE::Tasks::FTask Task;
	/** The game-thread seconds of StartTexture. */
	double StartGameThreadSeconds = 0.0;

	virtual bool IsDone() const override
	{
		return Task.IsCompleted();
	}

	virtual void Wait() const override
	{
		Task.Wait();
	}

	virtual double GetStartGameThreadSeconds() const override
	{
		return StartGameThreadSeconds;
	}

	virtual uint32 GetRequestId() const override
	{
		return RequestId;
	}

	uint32 RequestId = 0;
	/** The object whose StartTexture made the request (FImpl::ObjectId); FinishTexture refuses a request of another object. */
	uint64 OwnerObjectId = 0;
	/** The load of that object the request started with (FImpl::LoadId); after a Clear or another Load its results are not installed. */
	uint64 OwnerLoadId = 0;
};
}

namespace TextureModelPrivate
{
/**
 * The model that the objects of ETextureModelSharing::Shared with one model source and config file share. LoadLock is
 * held while the model loads, so that concurrent loads load it once. DataLock guards the layouts, which objects add
 * when they first need one.
 */
struct FSharedModel
{
	/** The source the model is read from. Held, so that the address in the key stays unique while the entry lives. */
	TSharedPtr<const IResourceSource> Source;
	UE::FMutex LoadLock;
	/** Set under LoadLock once the model is loaded; read without it by GetNumSharedModels. */
	std::atomic<bool> bLoaded{false};
	FProcessConfig Config;
	TSharedPtr<const FModelData> Model;
	TSharedPtr<const UE::TextureSynthesis::Stylization::FLipCoverage> Coverage;
	TArray<FHeadLayoutSignature> Signatures;
	TArray<EDetectedHeadLayout> SignatureLayouts;

	UE::FMutex DataLock;
	FLayoutResources Layouts[2];
};

/**
 * The shared models of the process by model source and config file. A TS config asset makes one source per import, so
 * the key names the asset and its content; a re-import makes a new source, and DropStaleSharedModels removes the
 * entries of the old one. The entries hold the source, so its address stays unique while they live.
 */
UE::FMutex SharedModelsLock;

TMap<FString, TWeakPtr<FSharedModel>>& SharedModels()
{
	static TMap<FString, TWeakPtr<FSharedModel>> Models;
	return Models;
}

TSharedRef<FSharedModel> FindOrAddSharedModel(const TSharedRef<const IResourceSource>& SourceRef, const FString& ConfigFile)
{
	const IResourceSource& Source = *SourceRef;
	const FString Key = FString::Printf(TEXT("%p|%s"), &Source, *ConfigFile);
	UE::TUniqueLock ScopeLock(SharedModelsLock);
	TMap<FString, TWeakPtr<FSharedModel>>& Models = SharedModels();
	for (auto It = Models.CreateIterator(); It; ++It)
	{
		if (!It.Value().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	if (const TSharedPtr<FSharedModel> Found = Models.FindRef(Key).Pin())
	{
		return Found.ToSharedRef();
	}
	const TSharedRef<FSharedModel> Added = MakeShared<FSharedModel>();
	Added->Source = SourceRef;
	Models.Add(Key, Added);
	return Added;
}
}

struct FTextureModel::FImpl
{
	/** See SetLogName; kept by Load and Clear. */
	FString LogName;
	/** Identifies the object for its lifetime; kept by Load and Clear. */
	uint64 ObjectId = 0;
	/** Identifies the current load; 0 while nothing is loaded. */
	uint64 LoadId = 0;
	bool bLoaded = false;
	/** The model this object shares with others (ETextureModelSharing::Shared); null for a private model or after a reload detached it. */
	TSharedPtr<TextureModelPrivate::FSharedModel> Shared;
	FProcessConfig Config;
	/** Shared with the requests in flight, which keep the model they started with. */
	TSharedPtr<const FModelData> Model;
	TSharedPtr<const UE::TextureSynthesis::Stylization::FLipCoverage> Coverage;
	TArray<FHeadLayoutSignature> Signatures;
	TArray<EDetectedHeadLayout> SignatureLayouts;
	FLayoutResources Layouts[2];
	/** Time stamp of a config file that failed to load, so that a broken file is reported once. */
	FDateTime FailedReloadStamp = FDateTime::MinValue();

	/** The head layout of the options of the last ITextureSynthesisModel::Load: the Expected layout of SetHeadMesh(Mesh, OutError). */
	EHeadLayout ExpectedLayout = EHeadLayout::Auto;

	bool bHasHead = false;
	EHeadLayout Layout = EHeadLayout::Auto;
	FHeadMesh Head;
	/** The normals of Head, one per corner, always computed from Head.Positions with ComputeAreaWeightedNormals. */
	TArray<FVector3f> HeadNormals;
	FHeadLayoutReport LayoutReport;

	TextureModelPrivate::FCachePtr Cache;
	/** See TextureModelPrivate::GHeadGeneration; changes with every MarkHeadMapsOld. */
	uint32 HeadGeneration = 0;
	int32 BakeCount = 0;

	TArray<FColor> SynthesisBGRA;
	TArray<float> SynthesisUnit;
	TArray<uint8> InputRGB8;
	FTextureRequestReport LastReport;
	FSynthesisTimings LastBake;
	FSynthesisTimings LastRequest;

	const FProcessConfigLayout& LayoutEntry() const
	{
		return GetLayout(Config, Layout == EHeadLayout::FNv2);
	}

	void MarkHeadMapsOld()
	{
		Cache.Reset();
		HeadGeneration = ++TextureModelPrivate::GHeadGeneration;
	}

	TextureModelPrivate::FBakeJob MakeBakeJob() const
	{
		TextureModelPrivate::FBakeJob Job;
		Job.Mesh.Positions = Head.Positions;
		Job.Mesh.Normals = HeadNormals;
		Job.Mesh.UVs = Head.UVs;
		Job.Settings = Config.Bake;
		Job.Lighting = Layouts[TextureModelPrivate::LayoutSlot(Layout)].Lighting;
		Job.AtlasSize = LayoutEntry().AtlasSize;
		Job.bPerStepDiagnostics = Config.bPerStepDiagnostics;
		Job.LogName = LogName;
		Job.Layout = Layout;
		return Job;
	}

	/** Puts the results of a finished request into the state: the baked head maps when the head did not change meanwhile, the timings and the report. */
	void TakeRequestResults(TextureModelPrivate::FRequestJob& Job)
	{
		if (Job.BakedCache.IsValid() && bHasHead && Job.HeadGeneration == HeadGeneration)
		{
			Cache = Job.BakedCache;
			++BakeCount;
			LastBake = MoveTemp(Job.BakeTimings);
		}
		else if (Job.BakedCache.IsValid())
		{
			UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': request #%u: the head changed while it ran, so the head maps it baked are dropped",
				TextureModelPrivate::LogNameOf(LogName), Job.RequestId);
		}
		SynthesisBGRA = MoveTemp(Job.SynthesisBGRA);
		SynthesisUnit = MoveTemp(Job.SynthesisUnit);
		InputRGB8 = MoveTemp(Job.InputRGB8);
		if (!Job.bSucceeded)
		{
			return;
		}
		LastRequest = MoveTemp(Job.Timings);
		LastReport = Job.Report;
	}

	/** The checks of a config that the reader cannot make: values compiled into the skin offset, and the lip mask the lip values were tuned on. */
	bool CheckConfig(const FProcessConfig& Candidate, FString& OutError) const
	{
		using namespace TextureModelPrivate;
		if (Candidate.Skin.OffsetMaxIterations != SkinOffsetMaxIterations || Candidate.Skin.OffsetMeanTolerance != SkinOffsetMeanTolerance)
		{
			return Fail(FString::Printf(TEXT("skin.offset_max_iterations and skin.offset_mean_tolerance must be %d and %g, the values the skin color offset is built with (SkinColor.h)."),
				SkinOffsetMaxIterations, SkinOffsetMeanTolerance), OutError);
		}
		if (Coverage.IsValid() && !Candidate.Source.LipMaskSha256.Equals(Coverage->MaskSha256, ESearchCase::IgnoreCase))
		{
			return Fail(FString::Printf(TEXT("source.lip_mask_sha256 %s differs from the bundled lip mask %s: the lip feather and opacity were tuned on another mask."),
				*Candidate.Source.LipMaskSha256, *Coverage->MaskSha256), OutError);
		}
		return true;
	}

	bool LoadSignatures(const IResourceSource& Source, FString& OutError)
	{
		using namespace TextureModelPrivate;
		Signatures.Reset();
		SignatureLayouts.Reset();
		for (const TCHAR* Name : SignatureFileNames)
		{
			const FString Path = Source.DescribeFile(CombineResourcePath(TEXT("HeadLayouts"), Name));
			TArray<uint8> Bytes;
			FString ReadError;
			if (!Source.Read(CombineResourcePath(TEXT("HeadLayouts"), Name), Bytes, ReadError))
			{
				return Fail(FString::Printf(TEXT("Cannot read the head layout signature %s"), *Path), OutError);
			}
			FHeadLayoutSignature Signature;
			EDetectedHeadLayout Detected = EDetectedHeadLayout::Unknown;
			FString Error;
			if (!ParseHeadLayoutSignature(Bytes, Signature, Detected, Error))
			{
				return Fail(FString::Printf(TEXT("Head layout signature %s: %s"), *Path, *Error), OutError);
			}
			Signatures.Add(MoveTemp(Signature));
			SignatureLayouts.Add(Detected);
		}
		return true;
	}

	/** Takes the lighting preset of a layout, which the process loads once, and uploads the GPU data of its requests: the lip coverage and, for FNv1, the sampling map. */
	bool EnsureLayout(EHeadLayout ForLayout, FString& OutError)
	{
		using namespace TextureModelPrivate;
		FLayoutResources& Resources = Layouts[LayoutSlot(ForLayout)];
		if (Resources.bLoaded)
		{
			return true;
		}
		if (Shared.IsValid())
		{
			bool bTaken = false;
			{
				UE::TUniqueLock ScopeLock(Shared->DataLock);
				if (Shared->Layouts[LayoutSlot(ForLayout)].bLoaded)
				{
					Resources = Shared->Layouts[LayoutSlot(ForLayout)];
					bTaken = true;
				}
			}
			if (bTaken)
			{
				UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': %ls layout taken from the shared model (%.1f MiB on the GPU, shared)", LogNameOf(LogName),
					LexToString(ForLayout), ToMiB(Resources.Static.IsValid() ? Resources.Static->GPUBytes : 0));
				return true;
			}
		}
		const double PrepareStart = FPlatformTime::Seconds();
		const FProcessConfigLayout& Entry = GetLayout(Config, ForLayout == EHeadLayout::FNv2);
		FLayoutResources Loaded;
		FString Error;
		Loaded.Lighting = GetLayoutLightingPreset(Config.ResourceSource.ToSharedRef(), Entry, Error);
		if (!Loaded.Lighting.IsValid())
		{
			return Fail(FString::Printf(TEXT("%s layout: %s"), LexToString(ForLayout), *Error), OutError);
		}
		if (Entry.bReproject)
		{
			const FString AssetDirectory = GetResourceDirectory(Entry.ReprojectionManifestFile);
			const FIntPoint DefaultSize(UE::TextureSynthesis::Stylization::FNv1OutputWidth, UE::TextureSynthesis::Stylization::FNv1OutputHeight);
			if (Entry.AtlasSize == DefaultSize && Config.ResourceSource == ConfigPrivate::FindResolvedDefaultSource()
				&& AssetDirectory == UE::TextureSynthesis::Stylization::DefaultFNv1AssetDirectory())
			{
				// The map of the default source is built once per process and shared.
				Loaded.Map = UE::TextureSynthesis::Stylization::GetDefaultFNv1SamplingMap(Error);
			}
			else
			{
				TSharedPtr<UE::TextureSynthesis::Stylization::FFNv1SamplingMap> Map = MakeShared<UE::TextureSynthesis::Stylization::FFNv1SamplingMap>();
				if (UE::TextureSynthesis::Stylization::BuildFNv1SamplingMap(*Config.ResourceSource, AssetDirectory, Entry.AtlasSize, *Map, Error))
				{
					Loaded.Map = Map;
				}
			}
			if (!Loaded.Map.IsValid())
			{
				return Fail(FString::Printf(TEXT("FNv1 sampling map of %s: %s"), *Config.ResourceSource->DescribeFile(AssetDirectory), *Error), OutError);
			}
		}
		const UE::TextureSynthesis::Stylization::FStylizationPipelineSettings Settings = MakePipelineSettings(Config, Entry, FIntVector::ZeroValue);
		if (!UE::TextureSynthesis::Stylization::ValidateStylizationSettings(Settings, Coverage.Get(), Loaded.Map.Get(), Error))
		{
			return Fail(FString::Printf(TEXT("%s layout: %s"), LexToString(ForLayout), *Error), OutError);
		}
		if (!UE::TextureSynthesis::Stylization::CreateStylizationStaticGPUData(Coverage, Loaded.Map, Loaded.Static, Error))
		{
			return Fail(FString::Printf(TEXT("%s layout, GPU data: %s"), LexToString(ForLayout), *Error), OutError);
		}
		Loaded.bLoaded = true;
		UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': %ls layout prepared in %.1f ms (lighting preset, %ls, %.1f MiB on the GPU uploaded in %.1f ms, %ls)",
			LogNameOf(LogName), LexToString(ForLayout), (FPlatformTime::Seconds() - PrepareStart) * 1000.0,
			Loaded.Map.IsValid() ? TEXT("FNv1 sampling map") : TEXT("no reprojection"), ToMiB(Loaded.Static->GPUBytes), Loaded.Static->UploadSeconds * 1000.0,
			Shared.IsValid() ? TEXT("shared") : TEXT("private"));
		Resources = MoveTemp(Loaded);
		if (Shared.IsValid())
		{
			// Another object may have loaded the layout meanwhile; the first one is kept, so that the GPU data exists once.
			UE::TUniqueLock ScopeLock(Shared->DataLock);
			FLayoutResources& SharedResources = Shared->Layouts[LayoutSlot(ForLayout)];
			if (SharedResources.bLoaded)
			{
				Resources = SharedResources;
			}
			else
			{
				SharedResources = Resources;
			}
		}
		return true;
	}

	/** Reads the config file again when its time stamp changed (or always with bForce) and drops what the changed sections feed. */
	bool Reload(bool bForce, FString& OutError)
	{
		using namespace TextureModelPrivate;
		if (!bForce && !HasProcessConfigChanged(Config))
		{
			return true;
		}
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(*Config.FilePath);
		if (!bForce && Stamp == FailedReloadStamp)
		{
			return Fail(TEXT("The changed config file failed to load before; the previous config stays in use."), OutError);
		}
		FProcessConfig Candidate;
		FString Error;
		TSharedPtr<FModelData> NewModel;
		TArray<EProcessConfigSection> Changed;
		bool bOk = ReloadProcessConfig(Config, Candidate, Error) && CheckConfig(Candidate, Error);
		if (bOk)
		{
			Changed = GetChangedSections(Config, Candidate);
			if (Changed.Contains(EProcessConfigSection::Model))
			{
				NewModel = MakeShared<FModelData>();
				bOk = NewModel->Load(Candidate, Error);
			}
		}
		if (!bOk)
		{
			FailedReloadStamp = Stamp;
			OutError = FString::Printf(TEXT("Config reload failed, the previous config stays in use: %s"), *Error);
			UE_LOGF(LogTextureSynthesis, Warning, "%ls", *OutError);
			return false;
		}
		FailedReloadStamp = FDateTime::MinValue();
		Config = MoveTemp(Candidate);
		if (Shared.IsValid() && !Changed.IsEmpty())
		{
			// The other objects keep the shared model as it was; this one goes on with its own copy.
			Shared.Reset();
			UE_LOGF(LogTextureSynthesis, Display, "The config %ls changed: this texture model object no longer shares its model.", *Config.FileDescription);
		}
		FString ChangedNames;
		for (const EProcessConfigSection Section : Changed)
		{
			switch (Section)
			{
			case EProcessConfigSection::Model:
				Model = MoveTemp(NewModel);
				ChangedNames += TEXT(" model");
				break;
			case EProcessConfigSection::Bake:
				MarkHeadMapsOld();
				ChangedNames += TEXT(" bake");
				break;
			case EProcessConfigSection::LayoutFNv1:
			case EProcessConfigSection::LayoutFNv2:
			{
				const EHeadLayout ChangedLayout = Section == EProcessConfigSection::LayoutFNv1 ? EHeadLayout::FNv1 : EHeadLayout::FNv2;
				Layouts[LayoutSlot(ChangedLayout)] = FLayoutResources();
				if (bHasHead && Layout == ChangedLayout)
				{
					MarkHeadMapsOld();
				}
				ChangedNames += Section == EProcessConfigSection::LayoutFNv1 ? TEXT(" layouts.FNv1") : TEXT(" layouts.FNv2");
				break;
			}
			case EProcessConfigSection::Source:
				ChangedNames += TEXT(" source");
				break;
			case EProcessConfigSection::Skin:
				ChangedNames += TEXT(" skin");
				break;
			case EProcessConfigSection::BaseStylization:
				ChangedNames += TEXT(" base_stylization");
				break;
			case EProcessConfigSection::Lips:
				ChangedNames += TEXT(" lips");
				break;
			case EProcessConfigSection::Timing:
				ChangedNames += TEXT(" timing");
				break;
			default:
				break;
			}
		}
		UE_LOGF(LogTextureSynthesis, Display, "Reloaded the config %ls; changed sections:%ls", *Config.FileDescription, ChangedNames.IsEmpty() ? TEXT(" none") : *ChangedNames);
		return true;
	}

	bool Bake(FString& OutError)
	{
		using namespace TextureModelPrivate;
		const double Start = FPlatformTime::Seconds();
		FString Error;
		if (!EnsureLayout(Layout, Error))
		{
			return Fail(Error, OutError);
		}
		const FBakeJob Job = MakeBakeJob();
		// The old maps are released before the bake, so that two caches are never held at once.
		MarkHeadMapsOld();
		FCachePtr NewCache;
		FSynthesisTimings Timings;
		if (!RunBake(Job, NewCache, Timings, OutError))
		{
			return false;
		}
		Cache = NewCache;
		++BakeCount;
		LastBake = MoveTemp(Timings);
		LastBake.TotalSeconds = FPlatformTime::Seconds() - Start;
		return true;
	}

	/**
	 * The checks of a request and everything it reads, taken on the game thread: the config reload, the layout's GPU
	 * data, and a bake when the head maps are old. Fills Job except its output.
	 */
	bool PrepareRequest(const FSynthesizeParams& Params, double StartSeconds, bool bForceReload, TextureModelPrivate::FRequestJob& Job, FString& OutError)
	{
		using namespace TextureModelPrivate;
		Job.RequestId = ++GNextRequestId;
		Job.CancelEpoch = GRequestCancelEpoch.load();
		Job.LogName = LogName;
		Job.StartSeconds = StartSeconds;
		FString ReloadError;
		Reload(bForceReload, ReloadError);
		Job.Timings.Steps.Add(FSynthesisStep{TEXT("Config time stamp check"), FPlatformTime::Seconds() - StartSeconds, 0.0, false});
		if (!bHasHead)
		{
			return Fail(TEXT("No head mesh is set: call SetHeadMesh first."), OutError);
		}
		if (Params.HFIndex < 0 || Params.HFIndex >= Model->LinearModel.GetNumCharacters())
		{
			return Fail(FString::Printf(TEXT("HFIndex %d is out of range: the model has characters 0 to %d."), Params.HFIndex, Model->LinearModel.GetNumCharacters() - 1), OutError);
		}
		const FProcessConfigLayout& Entry = LayoutEntry();
		const FIntPoint Size = Entry.AtlasSize;
		if (Params.Resolution != Size)
		{
			return Fail(FString::Printf(TEXT("The expected resolution %d x %d differs from the %s layout's output size %d x %d."), Params.Resolution.X, Params.Resolution.Y,
				LexToString(Layout), Size.X, Size.Y), OutError);
		}
		FString Error;
		if (!EnsureLayout(Layout, Error))
		{
			return Fail(Error, OutError);
		}
		Job.Params = Params;
		Job.Layout = Layout;
		Job.Model = Model;
		Job.Settings = MakePipelineSettings(Config, Entry, FIntVector(Params.LipColor.R, Params.LipColor.G, Params.LipColor.B));
		Job.RequestLayout = MakeTextureRequestLayout(Entry);
		Job.bPerStepDiagnostics = Config.bPerStepDiagnostics;
		Job.Static = Layouts[LayoutSlot(Layout)].Static;
		if (Cache.IsValid())
		{
			Job.Cache = Cache;
		}
		else
		{
			Job.Bake.Emplace(MakeBakeJob());
			Job.Bake->RequestId = Job.RequestId;
		}
		Job.HeadGeneration = HeadGeneration;
		// The buffers of the previous request are reused.
		Job.SynthesisBGRA = MoveTemp(SynthesisBGRA);
		Job.SynthesisUnit = MoveTemp(SynthesisUnit);
		Job.InputRGB8 = MoveTemp(InputRGB8);
		return true;
	}

	/** The log line of a request that starts, after PrepareRequest. */
	static void LogRequestStart(const TextureModelPrivate::FRequestJob& Job, const TCHAR* How)
	{
		UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': request #%u start (%ls): albedo %dx%d BGRA8 sRGB, %ls layout, character %d, skin %ls, lips %ls, %ls",
			TextureModelPrivate::LogNameOf(Job.LogName), Job.RequestId, How, Job.Params.Resolution.X, Job.Params.Resolution.Y, LexToString(Job.Layout), Job.Params.HFIndex,
			*Job.Params.SkinColor.ToHex().Left(6), *Job.Params.LipColor.ToHex().Left(6), Job.Bake.IsSet() ? TEXT("head maps to bake first") : TEXT("head maps cached"));
	}

	/** The log line of a request that ended, with its timings; GameThreadSeconds is the game-thread time of its start and finish. */
	static void LogRequestFinish(const TextureModelPrivate::FRequestJob& Job, double GameThreadSeconds)
	{
		if (!Job.bSucceeded)
		{
			UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': request #%u failed after %.1f ms: %ls", TextureModelPrivate::LogNameOf(Job.LogName), Job.RequestId,
				(FPlatformTime::Seconds() - Job.StartSeconds) * 1000.0, *Job.Error);
			return;
		}
		UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': request #%u finished: albedo %dx%d BGRA8 sRGB, %ls layout, total %.1f ms (work %.1f ms, head maps bake %.1f ms), "
			"%.2f ms on the game thread", TextureModelPrivate::LogNameOf(Job.LogName), Job.RequestId, Job.Params.Resolution.X, Job.Params.Resolution.Y, LexToString(Job.Layout),
			(FPlatformTime::Seconds() - Job.StartSeconds) * 1000.0, Job.Timings.TotalSeconds * 1000.0, Job.Report.bBakedHeadMaps ? Job.BakeTimings.TotalSeconds * 1000.0 : 0.0,
			GameThreadSeconds * 1000.0);
	}
};

const TCHAR* LexToString(EHeadLayout Layout)
{
	switch (Layout)
	{
	case EHeadLayout::FNv1:
		return TEXT("FNv1");
	case EHeadLayout::FNv2:
		return TEXT("FNv2");
	default:
		return TEXT("Auto");
	}
}

FTextureModel::FTextureModel()
	: Impl(MakePimpl<FImpl>())
{
	Impl->ObjectId = TextureModelPrivate::MakeModelId();
}

FTextureModel::~FTextureModel()
{
	Clear();
}

bool FTextureModel::Load(const FString& ConfigFile, FString& OutError, ETextureModelSharing Sharing)
{
	FString Error;
	const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(Error);
	if (!Source.IsValid())
	{
		Clear();
		const TextureModelPrivate::FErrorLogScope ErrorLog(TEXT("Load"), Impl->LogName, OutError);
		return TextureModelPrivate::Fail(Error, OutError);
	}
	return Load(Source.ToSharedRef(), ConfigFile, OutError, Sharing);
}

bool FTextureModel::Load(const TSharedRef<const IResourceSource>& Source, const FString& ConfigFile, FString& OutError, ETextureModelSharing Sharing)
{
	using namespace TextureModelPrivate;
#if !WITH_EDITOR
	// A game has no startup builds (TextureSynthesisModule.cpp). A game-thread Load of the default source starts them,
	// so that the FNv1 map builds while the model loads; otherwise each is made when first needed.
	if (IsInGameThread() && FApp::CanEverRender() && Source == ConfigPrivate::FindResolvedDefaultSource())
	{
		Stylization::StartDefaultFNv1SamplingMapBuild();
		Stylization::StartDefaultLipCoverageLoad();
	}
#endif
	Clear();
	const FErrorLogScope ErrorLog(TEXT("Load"), Impl->LogName, OutError);
	const double LoadStart = FPlatformTime::Seconds();
	UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': model load start (config %ls, %ls) from %ls", LogNameOf(Impl->LogName),
		ConfigFile.IsEmpty() ? TEXT("of the model source") : *ConfigFile, Sharing == ETextureModelSharing::Shared ? TEXT("shared") : TEXT("private"), *Source->GetDescription());
	FString Error;
	FImpl Loaded;
	Loaded.LogName = Impl->LogName;
	// How the model was obtained, for the log: loaded by this call, or taken from another object that shares it.
	const TCHAR* Obtained = TEXT("new, private");
	const auto LoadModel = [&Loaded, &Source, &ConfigFile, &Error, &OutError]()
	{
		const bool bConfigLoaded = ConfigFile.IsEmpty() ? LoadProcessConfig(Source, Loaded.Config, Error)
			: LoadProcessConfig(ConfigFile, Source, Loaded.Config, Error);
		if (!bConfigLoaded)
		{
			return Fail(Error, OutError);
		}
		const FString Path = Loaded.Config.FileDescription;
		if (Loaded.Config.FilePath.IsEmpty())
		{
			UE_LOGF(LogTextureSynthesis, Display, "The config %ls is inside a TS config asset: the config hot reload is off. It works with the loose Resources folder only "
				"(TextureSynthesis.ModelSource or -TextureSynthesisModel=<Resources folder>); import the folder into the asset to keep a change.", *Path);
		}
		Loaded.Coverage = GetLipCoverage(Source, Error);
		if (!Loaded.Coverage.IsValid())
		{
			return Fail(FString::Printf(TEXT("The lip coverage of %s did not load: %s"), *Source->GetDescription(), *Error), OutError);
		}
		if (!Loaded.CheckConfig(Loaded.Config, Error))
		{
			return Fail(FString::Printf(TEXT("Process config %s: %s"), *Path, *Error), OutError);
		}
		const TSharedRef<FModelData> NewModel = MakeShared<FModelData>();
		if (!NewModel->Load(Loaded.Config, Error) || !Loaded.LoadSignatures(*Loaded.Config.ResourceSource, Error))
		{
			return Fail(Error, OutError);
		}
		Loaded.Model = NewModel;
		return true;
	};

	if (Sharing == ETextureModelSharing::Shared)
	{
		const TSharedRef<FSharedModel> Shared = FindOrAddSharedModel(Source, ConfigFile);
		UE::TUniqueLock LoadLock(Shared->LoadLock);
		if (Shared->bLoaded)
		{
			Obtained = TEXT("shared, taken from another object, no load");
			Loaded.Config = Shared->Config;
			Loaded.Model = Shared->Model;
			Loaded.Coverage = Shared->Coverage;
			Loaded.Signatures = Shared->Signatures;
			Loaded.SignatureLayouts = Shared->SignatureLayouts;
		}
		else
		{
			// A failed load leaves the entry unloaded, so the next object tries again.
			if (!LoadModel())
			{
				return false;
			}
			Shared->Config = Loaded.Config;
			Shared->Model = Loaded.Model;
			Shared->Coverage = Loaded.Coverage;
			Shared->Signatures = Loaded.Signatures;
			Shared->SignatureLayouts = Loaded.SignatureLayouts;
			Shared->bLoaded = true;
			Obtained = TEXT("new, shared with the next objects");
		}
		Loaded.Shared = Shared;
	}
	else if (!LoadModel())
	{
		return false;
	}
	Loaded.bLoaded = true;
	Loaded.ObjectId = Impl->ObjectId;
	Loaded.LoadId = MakeModelId();
	*Impl = MoveTemp(Loaded);
	UE_LOGF(LogTextureSynthesis, Display, "Texture model '%ls': model %ls ready in %.2f s from %ls (%ls; %d characters, %.1f MiB, synthesis %dx%d)",
		LogNameOf(Impl->LogName), *Impl->Model->LinearModel.GetModelVersion(), FPlatformTime::Seconds() - LoadStart, *Impl->Config.ResourceSource->GetDescription(), Obtained,
		Impl->Model->LinearModel.GetNumCharacters(), ToMiB(Impl->Model->LinearModel.GetAllocatedSize()), Impl->Model->LinearModel.GetTextureSize(),
		Impl->Model->LinearModel.GetTextureSize());
	UE::TUniqueLock ScopeLock(LiveModelsLock);
	LiveModels().AddUnique(this);
	return true;
}

bool FTextureModel::PrepareLayout(EHeadLayout Layout, FString& OutError)
{
	using namespace TextureModelPrivate;
	const FErrorLogScope ErrorLog(TEXT("PrepareLayout"), Impl->LogName, OutError);
	if (!IsValid())
	{
		return Fail(TEXT("The texture model is not loaded."), OutError);
	}
	if (Layout != EHeadLayout::FNv1 && Layout != EHeadLayout::FNv2)
	{
		return Fail(TEXT("PrepareLayout needs the FNv1 or the FNv2 layout."), OutError);
	}
	return Impl->EnsureLayout(Layout, OutError);
}

int64 FTextureModel::GetLoadedModelBytes()
{
	using namespace TextureModelPrivate;
	UE::TUniqueLock ScopeLock(LiveModelsLock);
	TSet<const FModelData*> Counted;
	int64 Bytes = 0;
	for (const FTextureModel* Model : LiveModels())
	{
		const FModelData* Data = Model->Impl->Model.Get();
		if (Data && !Counted.Contains(Data))
		{
			Counted.Add(Data);
			Bytes += Data->LinearModel.GetAllocatedSize();
		}
	}
	return Bytes;
}

int32 FTextureModel::CancelRequestsInFlight(double TimeoutSeconds, bool bStopNewRequests)
{
	using namespace TextureModelPrivate;
	check(IsInGameThread());
	if (bStopNewRequests)
	{
		bRequestsStopped.store(true);
	}
	TArray<UE::Tasks::FTask> Tasks;
	{
		FRequestsInFlight& Requests = RequestsInFlight();
		UE::TUniqueLock Lock(Requests.Mutex);
		Tasks = MoveTemp(Requests.Tasks);
	}
	Tasks.RemoveAllSwap([](const UE::Tasks::FTask& Task)
	{
		return Task.IsCompleted();
	});
	if (Tasks.IsEmpty())
	{
		return 0;
	}
	++GRequestCancelEpoch;
	// The tasks wait for render commands, which the render thread runs meanwhile. A task that has not started may be run
	// here by the wait; it then stops at its first step, as the epoch changed above.
	const double Start = FPlatformTime::Seconds();
	const bool bEnded = UE::Tasks::Wait(Tasks, FTimespan::FromSeconds(FMath::Max(TimeoutSeconds, 0.0)));
	UE_CLOGF(!bEnded, LogTextureSynthesis, Warning, "%d texture request(s) were canceled, but not all of them ended within %.1f s.", Tasks.Num(), TimeoutSeconds);
	UE_CLOGF(bEnded, LogTextureSynthesis, Log, "%d texture request(s) were canceled and ended in %.1f ms.", Tasks.Num(), (FPlatformTime::Seconds() - Start) * 1000.0);
	if (!bEnded)
	{
		FRequestsInFlight& Requests = RequestsInFlight();
		UE::TUniqueLock Lock(Requests.Mutex);
		Requests.Tasks.Append(Tasks);
	}
	return Tasks.Num();
}

int32 FTextureModel::GetNumRequestsInFlight()
{
	using namespace TextureModelPrivate;
	FRequestsInFlight& Requests = RequestsInFlight();
	UE::TUniqueLock Lock(Requests.Mutex);
	int32 Count = 0;
	for (const UE::Tasks::FTask& Task : Requests.Tasks)
	{
		Count += Task.IsCompleted() ? 0 : 1;
	}
	return Count;
}

int32 FTextureModel::GetNumSharedModels()
{
	using namespace TextureModelPrivate;
	UE::TUniqueLock ScopeLock(SharedModelsLock);
	int32 Count = 0;
	for (const TPair<FString, TWeakPtr<FSharedModel>>& Pair : SharedModels())
	{
		const TSharedPtr<FSharedModel> Shared = Pair.Value.Pin();
		Count += Shared.IsValid() && Shared->bLoaded ? 1 : 0;
	}
	return Count;
}

int32 FTextureModel::DropStaleSharedModels()
{
	using namespace TextureModelPrivate;
	{
		UE::TUniqueLock LipCoverageLock(LipCoveragesLock);
		RemoveStaleLipCoverages();
	}
	UE::TUniqueLock ScopeLock(SharedModelsLock);
	int32 Dropped = 0;
	for (auto It = SharedModels().CreateIterator(); It; ++It)
	{
		const TSharedPtr<FSharedModel> Shared = It.Value().Pin();
		if (!Shared.IsValid())
		{
			It.RemoveCurrent();
		}
		else if (Shared->Source.IsValid() && !Shared->Source->IsCurrent())
		{
			UE_LOGF(LogTextureSynthesis, Display, "Shared texture model of %ls dropped: its source changed; the next load reads the new files", *Shared->Source->GetDescription());
			It.RemoveCurrent();
			++Dropped;
		}
	}
	return Dropped;
}

bool FTextureModel::ValidateModelSource(const FString& Directory, FModelSourceReport& OutReport, FString& OutError)
{
	if (Directory.IsEmpty() || !IFileManager::Get().DirectoryExists(*Directory))
	{
		return TextureModelPrivate::Fail(FString::Printf(TEXT("%s is not a folder."), *FPaths::ConvertRelativePathToFull(Directory)), OutError);
	}
	return ValidateModelSource(MakeFolderResourceSource(Directory), OutReport, OutError);
}

bool FTextureModel::ValidateModelSource(const IResourceSource& Source, FModelSourceReport& OutReport, FString& OutError)
{
	return ValidateModelSource(MakeShared<TextureModelPrivate::FBorrowedResourceSource>(Source), OutReport, OutError);
}

bool FTextureModel::ValidateModelSource(const TSharedRef<const IResourceSource>& Source, FModelSourceReport& OutReport, FString& OutError)
{
	using namespace TextureModelPrivate;
	FString Error;
	const TSharedRef<FRecordingResourceSource> Recording = MakeShared<FRecordingResourceSource>(Source);
	FImpl Loaded;
	if (!LoadProcessConfig(Recording, Loaded.Config, Error))
	{
		return Fail(Error, OutError);
	}
	const TSharedRef<UE::TextureSynthesis::Stylization::FLipCoverage> Coverage = MakeShared<UE::TextureSynthesis::Stylization::FLipCoverage>();
	if (!UE::TextureSynthesis::Stylization::LoadLipCoverage(*Recording, UE::TextureSynthesis::Stylization::DefaultLipMaskDirectory(), *Coverage, Error))
	{
		return Fail(FString::Printf(TEXT("Lip coverage: %s"), *Error), OutError);
	}
	Loaded.Coverage = Coverage;
	if (!Loaded.CheckConfig(Loaded.Config, Error))
	{
		return Fail(FString::Printf(TEXT("Process config %s: %s"), *Loaded.Config.FileDescription, *Error), OutError);
	}
	const TSharedRef<FModelData> NewModel = MakeShared<FModelData>();
	Loaded.Model = NewModel;
	if (!NewModel->Load(Loaded.Config, Error) || !Loaded.LoadSignatures(*Recording, Error))
	{
		return Fail(Error, OutError);
	}
	for (const EHeadLayout ForLayout : {EHeadLayout::FNv1, EHeadLayout::FNv2})
	{
		const FProcessConfigLayout& Entry = GetLayout(Loaded.Config, ForLayout == EHeadLayout::FNv2);
		UE::TextureSynthesis::Baking::FLayerStackSettings Settings;
		TSharedPtr<const UE::TextureSynthesis::Baking::FCurvatureGeneratorKernels> Kernels;
		FString Identity;
		if (!LoadLayoutLightingPreset(*Recording, Entry, Settings, Kernels, Identity, Error))
		{
			return Fail(FString::Printf(TEXT("%s layout: %s"), LexToString(ForLayout), *Error), OutError);
		}
		TSharedPtr<UE::TextureSynthesis::Stylization::FFNv1SamplingMap> Map;
		if (Entry.bReproject)
		{
			Map = MakeShared<UE::TextureSynthesis::Stylization::FFNv1SamplingMap>();
			const FString AssetDirectory = GetResourceDirectory(Entry.ReprojectionManifestFile);
			if (!UE::TextureSynthesis::Stylization::BuildFNv1SamplingMap(*Recording, AssetDirectory, Entry.AtlasSize, *Map, Error))
			{
				return Fail(FString::Printf(TEXT("FNv1 sampling map of %s: %s"), *Recording->DescribeFile(AssetDirectory), *Error), OutError);
			}
		}
		const UE::TextureSynthesis::Stylization::FStylizationPipelineSettings PipelineSettings = MakePipelineSettings(Loaded.Config, Entry, FIntVector::ZeroValue);
		if (!UE::TextureSynthesis::Stylization::ValidateStylizationSettings(PipelineSettings, &Coverage.Get(), Map.Get(), Error))
		{
			return Fail(FString::Printf(TEXT("%s layout: %s"), LexToString(ForLayout), *Error), OutError);
		}
	}
	OutReport.Description = Source->GetDescription();
	OutReport.ModelVersion = Loaded.Model->LinearModel.GetModelVersion();
	OutReport.NumCharacters = Loaded.Model->LinearModel.GetNumCharacters();
	OutReport.SynthesisSize = Loaded.Model->LinearModel.GetTextureSize();
	OutReport.Layouts.Reset();
	for (const EHeadLayout ForLayout : {EHeadLayout::FNv1, EHeadLayout::FNv2})
	{
		const FIntPoint AtlasSize = GetLayout(Loaded.Config, ForLayout == EHeadLayout::FNv2).AtlasSize;
		OutReport.Layouts.Add(FString::Printf(TEXT("%s %dx%d"), LexToString(ForLayout), AtlasSize.X, AtlasSize.Y));
		(ForLayout == EHeadLayout::FNv2 ? OutReport.FNv2TextureSize : OutReport.FNv1TextureSize) = AtlasSize;
	}
	OutReport.Files = Recording->GetFiles();
	return true;
}

bool FTextureModel::IsValid() const
{
	return Impl->bLoaded;
}

void FTextureModel::Clear()
{
	{
		UE::TUniqueLock ScopeLock(TextureModelPrivate::LiveModelsLock);
		TextureModelPrivate::LiveModels().Remove(this);
		TextureModelPrivate::PendingForcedReloads().Remove(this);
	}
	FString LogName = MoveTemp(Impl->LogName);
	const uint64 ObjectId = Impl->ObjectId;
	*Impl = FImpl();
	Impl->LogName = MoveTemp(LogName);
	Impl->ObjectId = ObjectId;
}

void FTextureModel::SetLogName(const FString& InLogName)
{
	Impl->LogName = InLogName;
}

const FString& FTextureModel::GetLogName() const
{
	return Impl->LogName;
}

FString FTextureModel::GetConfigFile() const
{
	return Impl->Config.FileDescription;
}

bool FTextureModel::ReloadConfig(bool bForce, FString& OutError)
{
	if (!IsValid())
	{
		return TextureModelPrivate::Fail(TEXT("The texture model is not loaded."), OutError);
	}
	const bool bForcedByCommand = TextureModelPrivate::ConsumeForcedReload(this);
	return Impl->Reload(bForce || bForcedByCommand, OutError);
}

FString FTextureModel::GetModelVersion() const
{
	return IsValid() ? Impl->Model->LinearModel.GetModelVersion() : FString();
}

bool FTextureModel::ReadModelVersion(FString& OutModelVersion, FString& OutError)
{
	OutModelVersion.Reset();
	FString Error;
	const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(Error);
	if (!Source.IsValid())
	{
		return TextureModelPrivate::Fail(Error, OutError);
	}
	return ReadModelVersion(Source.ToSharedRef(), OutModelVersion, OutError);
}

bool FTextureModel::ReadModelVersion(const TSharedRef<const IResourceSource>& Source, FString& OutModelVersion, FString& OutError)
{
	using namespace TextureModelPrivate;
	OutModelVersion.Reset();
	FString Error;
	FProcessConfig Config;
	if (!LoadProcessConfig(Source, Config, Error))
	{
		return Fail(Error, OutError);
	}
	const FString ParamsPath = CombineResourcePath(Config.Model.LinearModelDirectory, TEXT("ts_params.json"));
	FString Text;
	TSharedPtr<FJsonObject> Params;
	if (!ReadResourceText(*Source, ParamsPath, Text, Error))
	{
		return Fail(Error, OutError);
	}
	// ts_params.json holds the version in its "model" object.
	const TSharedPtr<FJsonObject>* ModelObject = nullptr;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Params) || !Params.IsValid() || !Params->TryGetObjectField(TEXT("model"), ModelObject)
		|| !(*ModelObject)->TryGetStringField(TEXT("ts_version"), OutModelVersion) || OutModelVersion.IsEmpty())
	{
		return Fail(FString::Printf(TEXT("%s holds no ts_version."), *Source->DescribeFile(ParamsPath)), OutError);
	}
	return true;
}

bool FTextureModel::ReadContentVersion(const TSharedRef<const IResourceSource>& Source, FString& OutVersion, FString& OutError) const
{
	using namespace TextureModelPrivate;
	OutVersion.Reset();
	FString LinearModelVersion;
	TArray<uint8> ConfigBytes;
	FString Error;
	FProcessConfig Config;
	if (!ReadModelVersion(Source, LinearModelVersion, OutError) || !Source->Read(TEXT("Config/texture_synthesis.json"), ConfigBytes, OutError))
	{
		return false;
	}
	if (!LoadProcessConfig(Source, Config, Error))
	{
		return Fail(Error, OutError);
	}
	FBlake3 ConfigHasher;
	ConfigHasher.Update(ConfigBytes.GetData(), ConfigBytes.Num());
	const FString ConfigVersion = FString::Printf(TEXT("%s-%s"), *LinearModelVersion, *LexToString(ConfigHasher.Finalize()).Left(16));

	// Every other model file the stylization reads changes pixels too (picker spaces, masks, lighting presets, curvature
	// kernels, reprojection, head layouts), so all of them are hashed, by path and bytes. The linear model's folder is
	// identified by its ts_version, which every export of a trained model changes, except for the model picker that the skin
	// palette is built from, which is hashed too; READMEs are documentation.
	TArray<FString> Paths;
	if (!Source->GetFilePaths(Paths, Error))
	{
		return Fail(Error, OutError);
	}
	const FString LinearModelPrefix = Config.Model.LinearModelDirectory + TEXT("/");
	const FString ModelPickerPath = CombineResourcePath(Config.Model.LinearModelDirectory, ModelPickerFileName);
	FBlake3 FilesHasher;
	for (const FString& Path : Paths)
	{
		const bool bInLinearModel = !Config.Model.LinearModelDirectory.IsEmpty() && Path.StartsWith(LinearModelPrefix, ESearchCase::CaseSensitive) && Path != ModelPickerPath;
		if (bInLinearModel || Path.EndsWith(TEXT(".md")))
		{
			continue;
		}
		TArray<uint8> Bytes;
		if (!Source->Read(Path, Bytes, Error))
		{
			return Fail(Error, OutError);
		}
		const FTCHARToUTF8 PathUtf8(*Path);
		const int64 PathSize = PathUtf8.Length();
		const int64 FileSize = Bytes.Num();
		FilesHasher.Update(&PathSize, sizeof(PathSize));
		FilesHasher.Update(PathUtf8.Get(), PathSize);
		FilesHasher.Update(&FileSize, sizeof(FileSize));
		FilesHasher.Update(Bytes.GetData(), FileSize);
	}
	const FString FilesHash = LexToString(FilesHasher.Finalize()).Left(16);
	OutVersion = FString::Printf(TEXT("%s-%s"), *ConfigVersion, *FilesHash);
	return true;
}

int32 FTextureModel::GetNumCharacters() const
{
	return IsValid() ? Impl->Model->LinearModel.GetNumCharacters() : 0;
}

FString FTextureModel::GetCharacterName(int32 HFIndex) const
{
	return IsValid() ? Impl->Model->LinearModel.GetCharacterName(HFIndex) : FString();
}

int32 FTextureModel::GetSynthesisSize() const
{
	return IsValid() ? Impl->Model->LinearModel.GetTextureSize() : 0;
}

bool FTextureModel::SetHeadMesh(const FHeadMeshView& Mesh, EHeadLayout Expected, FString& OutError)
{
	using namespace TextureModelPrivate;
	const FErrorLogScope ErrorLog(TEXT("SetHeadMesh"), Impl->LogName, OutError);
	if (!IsValid())
	{
		return Fail(TEXT("The texture model is not loaded."), OutError);
	}
	FString Error;
	if (!ValidateView(Mesh, true, Error))
	{
		return Fail(Error, OutError);
	}
	const FHeadLayoutMatch Match = DetectHeadLayout(Mesh.UVs, Impl->Signatures, Impl->SignatureLayouts);
	FHeadLayoutReport& Report = Impl->LayoutReport;
	Report.Layout = ToHeadLayout(Match.Layout);
	Report.OverlapBest = Match.OverlapBest;
	Report.OverlapSecond = Match.OverlapSecond;
	Report.WindingShare = Match.WindingShare;
	Report.NumTriangles = Match.NumTriangles;
	Report.Status = LexToString(Match.Status);
	if (Match.Status != EHeadLayoutStatus::Ok || Report.Layout == EHeadLayout::Auto)
	{
		return Fail(FString::Printf(TEXT("The head UVs match no known layout: %s (best candidate %s, overlap %.4f, other layout %.4f, winding share %.4f, %d triangles)."),
			*Report.Status, LexToString(Match.BestCandidate), Match.OverlapBest, Match.OverlapSecond, Match.WindingShare, Match.NumTriangles), OutError);
	}
	if (Expected != EHeadLayout::Auto && Expected != Report.Layout)
	{
		return Fail(FString::Printf(TEXT("The head UVs are the %s layout, but the caller expects %s."), LexToString(Report.Layout), LexToString(Expected)), OutError);
	}
	// The normals depend on the positions only, so an equal mesh means equal results.
	TArray<FVector3f> Normals;
	if (!ComputeAreaWeightedNormals(Mesh.Positions, Normals, Error) || !Impl->EnsureLayout(Report.Layout, Error))
	{
		return Fail(Error, OutError);
	}
	FHeadMesh& Head = Impl->Head;
	const bool bUnchanged = Impl->bHasHead && Impl->Layout == Report.Layout && BytesEqual(Mesh.Positions, Head.GetPositions())
		&& BytesEqual(Mesh.UVs, Head.GetUVs());
	if (bUnchanged)
	{
		UE_LOGF(LogTextureSynthesis, Verbose, "Texture model '%ls': head set again unchanged (%ls layout); the head maps are kept", LogNameOf(Impl->LogName),
			LexToString(Report.Layout));
		return true;
	}
	Head.Positions = TArray<FVector3f>(Mesh.Positions.GetData(), Mesh.Positions.Num());
	Impl->HeadNormals = MoveTemp(Normals);
	Head.UVs = TArray<FVector2f>(Mesh.UVs.GetData(), Mesh.UVs.Num());
	Impl->Layout = Report.Layout;
	Impl->bHasHead = true;
	Impl->MarkHeadMapsOld();
	const FIntPoint Size = Impl->LayoutEntry().AtlasSize;
	UE_LOGF(LogTextureSynthesis, Display, "Texture model '%ls': head set: %ls layout detected (overlap %.3f, other layout %.3f, expected %ls), %d vertices, %d triangles; "
		"output %dx%d BGRA8 sRGB; head maps to bake", LogNameOf(Impl->LogName), LexToString(Report.Layout), Report.OverlapBest, Report.OverlapSecond, LexToString(Expected),
		Head.Positions.Num(), Head.NumTriangles(), Size.X, Size.Y);
	return true;
}

bool FTextureModel::UpdateHeadMesh(const FHeadMeshView& Mesh, FString& OutError)
{
	using namespace TextureModelPrivate;
	const FErrorLogScope ErrorLog(TEXT("UpdateHeadMesh"), Impl->LogName, OutError);
	if (!HasHeadMesh())
	{
		return Fail(TEXT("UpdateHeadMesh needs a head set with SetHeadMesh first."), OutError);
	}
	FString Error;
	if (!ValidateView(Mesh, false, Error))
	{
		return Fail(Error, OutError);
	}
	FHeadMesh& Head = Impl->Head;
	if (Mesh.Positions.Num() != Head.Positions.Num())
	{
		return Fail(FString::Printf(TEXT("UpdateHeadMesh needs the topology of the current head: %d triangles, not %d. Use SetHeadMesh for another mesh."),
			Head.NumTriangles(), Mesh.NumTriangles()), OutError);
	}
	// The normals depend on the positions only, so equal positions mean equal normals.
	if (BytesEqual(Mesh.Positions, Head.GetPositions()))
	{
		UE_LOGF(LogTextureSynthesis, Verbose, "Texture model '%ls': head updated unchanged; the head maps are kept", LogNameOf(Impl->LogName));
		return true;
	}
	TArray<FVector3f> Normals;
	if (!ComputeAreaWeightedNormals(Mesh.Positions, Normals, Error))
	{
		return Fail(Error, OutError);
	}
	Head.Positions = TArray<FVector3f>(Mesh.Positions.GetData(), Mesh.Positions.Num());
	Impl->HeadNormals = MoveTemp(Normals);
	Impl->MarkHeadMapsOld();
	UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': head updated: %d vertices, %ls layout; head maps to bake", LogNameOf(Impl->LogName), Head.Positions.Num(),
		LexToString(Impl->Layout));
	return true;
}

bool FTextureModel::HasHeadMesh() const
{
	return IsValid() && Impl->bHasHead;
}

EHeadLayout FTextureModel::GetHeadLayout() const
{
	return HasHeadMesh() ? Impl->Layout : EHeadLayout::Auto;
}

const FHeadLayoutReport& FTextureModel::GetHeadLayoutReport() const
{
	return Impl->LayoutReport;
}

const FHeadMesh& FTextureModel::GetHeadMesh() const
{
	return Impl->Head;
}

TConstArrayView<FVector3f> FTextureModel::GetHeadNormals() const
{
	return HasHeadMesh() ? TConstArrayView<FVector3f>(Impl->HeadNormals) : TConstArrayView<FVector3f>();
}

bool FTextureModel::AreHeadMapsCurrent() const
{
	return HasHeadMesh() && Impl->Cache.IsValid();
}

bool FTextureModel::BakeHeadMaps(FString& OutError, bool bForce)
{
	using namespace TextureModelPrivate;
	const FErrorLogScope ErrorLog(TEXT("BakeHeadMaps"), Impl->LogName, OutError);
	if (!IsValid())
	{
		return Fail(TEXT("The texture model is not loaded."), OutError);
	}
	FString ReloadError;
	Impl->Reload(ConsumeForcedReload(this), ReloadError);
	if (!HasHeadMesh())
	{
		return Fail(TEXT("No head mesh is set: call SetHeadMesh first."), OutError);
	}
	if (!bForce && AreHeadMapsCurrent())
	{
		return true;
	}
	return Impl->Bake(OutError);
}

int32 FTextureModel::GetBakeCount() const
{
	return Impl->BakeCount;
}

FIntPoint FTextureModel::GetTextureSize() const
{
	return HasHeadMesh() ? Impl->LayoutEntry().AtlasSize : FIntPoint::ZeroValue;
}

bool FTextureModel::GetTexture(TArrayView<FColor> OutData, const FSynthesizeParams& Params, FString& OutError)
{
	using namespace TextureModelPrivate;
	const double Start = FPlatformTime::Seconds();
	const FErrorLogScope ErrorLog(TEXT("GetTexture"), Impl->LogName, OutError);
	if (!IsValid())
	{
		return Fail(TEXT("The texture model is not loaded."), OutError);
	}
	FRequestJob Job;
	if (!Impl->PrepareRequest(Params, Start, ConsumeForcedReload(this), Job, OutError))
	{
		Impl->TakeRequestResults(Job);
		return false;
	}
	const FIntPoint Size = Params.Resolution;
	if (OutData.Num() != Size.X * Size.Y)
	{
		Impl->TakeRequestResults(Job);
		return Fail(FString::Printf(TEXT("The output buffer holds %d pixels; the texture needs %d x %d."), OutData.Num(), Size.X, Size.Y), OutError);
	}
	if (Job.Bake.IsSet())
	{
		// The old maps are released before the bake, so that two caches are never held at once.
		Impl->MarkHeadMapsOld();
		Job.HeadGeneration = Impl->HeadGeneration;
	}
	Job.Output = OutData;
	FImpl::LogRequestStart(Job, TEXT("blocking"));
	RunRequest(Job);
	FImpl::LogRequestFinish(Job, FPlatformTime::Seconds() - Start);
	Impl->TakeRequestResults(Job);
	if (!Job.bSucceeded)
	{
		OutError = Job.Error;
		return false;
	}
	return true;
}

TSharedPtr<FTextureRequestTask> FTextureModel::StartTexture(const FSynthesizeParams& Params, FString& OutError, bool bKeepOnGPU)
{
	using namespace TextureModelPrivate;
	check(IsInGameThread());
	const double Start = FPlatformTime::Seconds();
	const FErrorLogScope ErrorLog(TEXT("StartTexture"), Impl->LogName, OutError);
	if (!IsValid())
	{
		Fail(TEXT("The texture model is not loaded."), OutError);
		return nullptr;
	}
	if (bRequestsStopped.load())
	{
		Fail(TEXT("Texture requests are stopped: the engine exits or the module TextureSynthesis shuts down."), OutError);
		return nullptr;
	}
	const TSharedRef<FRequestJob> Job = MakeShared<FRequestJob>();
	if (!Impl->PrepareRequest(Params, Start, ConsumeForcedReload(this), *Job, OutError))
	{
		Impl->TakeRequestResults(*Job);
		return nullptr;
	}
	Job->bKeepOnGPU = bKeepOnGPU && UE::TextureSynthesis::Stylization::CanOutputRequestToTexture();
	if (!Job->bKeepOnGPU)
	{
		// Allocated, not written: the task writes the pixels.
		Job->Image.Init(Params.Resolution.X, Params.Resolution.Y, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
		const TArrayView64<FColor> Pixels = Job->Image.AsBGRA8();
		Job->Output = TArrayView<FColor>(Pixels.GetData(), static_cast<int32>(Pixels.Num()));
	}
	const TSharedRef<FTextureRequestTaskImpl> Task = MakeShared<FTextureRequestTaskImpl>();
	Task->Job = Job;
	Task->RequestId = Job->RequestId;
	Task->OwnerObjectId = Impl->ObjectId;
	Task->OwnerLoadId = Impl->LoadId;
	FImpl::LogRequestStart(*Job, GIsThreadedRendering ? TEXT("on a task") : TEXT("on the game thread, no rendering thread"));
	if (GIsThreadedRendering)
	{
		// Background priority: the request mostly waits for render commands and the GPU, so it does not hold a worker that
		// the frame's tasks need.
		Task->Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Job]()
		{
			RunRequest(*Job);
		}, LowLevelTasks::ETaskPriority::BackgroundNormal);
		TrackRequest(Task->Task);
	}
	else
	{
		// Without a rendering thread the game thread runs the render commands, so a task would wait for the thread that
		// waits for it (-onethread). The request runs here as GetTexture's does, and the task, never launched, is done.
		RunRequest(*Job);
	}
	Task->StartGameThreadSeconds = FPlatformTime::Seconds() - Start;
	return Task;
}

bool FTextureModel::FinishTexture(FTextureRequestTask& Task, FImage& OutImage, FString& OutError)
{
	TSharedPtr<const FTextureSynthesisGPUImage> GPUImage;
	if (!FinishTexture(Task, OutImage, GPUImage, OutError))
	{
		return false;
	}
	if (GPUImage.IsValid())
	{
		return TextureModelPrivate::Fail(TEXT("The texture request kept its output on the GPU; FinishTexture with a GPU image takes it."), OutError);
	}
	return true;
}

bool FTextureModel::FinishTexture(FTextureRequestTask& Task, FImage& OutImage, TSharedPtr<const FTextureSynthesisGPUImage>& OutGPUImage, FString& OutError)
{
	using namespace TextureModelPrivate;
	OutGPUImage.Reset();
	check(IsInGameThread());
	const double FinishStart = FPlatformTime::Seconds();
	// Requests of this kind are FTextureRequestTaskImpl; the other kinds make their own.
	if (!Task.IsOfKind(&StylizedRequestKind))
	{
		return Fail(TEXT("The texture request was made by another kind of texture model."), OutError);
	}
	FTextureRequestTaskImpl& Started = static_cast<FTextureRequestTaskImpl&>(Task);
	if (Started.OwnerObjectId != Impl->ObjectId)
	{
		return Fail(TEXT("The texture request belongs to another texture model object."), OutError);
	}
	if (!Started.Job.IsValid())
	{
		return Fail(TEXT("The texture request was already finished."), OutError);
	}
	if (!Started.IsDone())
	{
		return Fail(TEXT("The texture request is still running."), OutError);
	}
	const TSharedPtr<FRequestJob> Job = MoveTemp(Started.Job);
	// Logged before TakeRequestResults, which moves the timings into the state.
	FImpl::LogRequestFinish(*Job, Started.StartGameThreadSeconds + (FPlatformTime::Seconds() - FinishStart));
	if (IsValid() && Started.OwnerLoadId == Impl->LoadId)
	{
		Impl->TakeRequestResults(*Job);
	}
	else
	{
		UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': request #%u dropped: the model was cleared or loaded again while it ran", LogNameOf(Job->LogName),
			Job->RequestId);
	}
	if (!Job->bSucceeded)
	{
		OutError = Job->Error;
		return false;
	}
	if (Job->bKeepOnGPU)
	{
		OutGPUImage = MakeShared<const FTextureSynthesisGPUImage>(MoveTemp(Job->OutputTexture), EGammaSpace::sRGB);
		return true;
	}
	OutImage = MoveTemp(Job->Image);
	return true;
}

TConstArrayView<uint8> FTextureModel::GetLastSynthesizedInput() const
{
	return Impl->InputRGB8;
}

const FTextureRequestReport& FTextureModel::GetLastRequestReport() const
{
	return Impl->LastReport;
}

const FSynthesisTimings& FTextureModel::GetLastBakeTimings() const
{
	return Impl->LastBake;
}

const FSynthesisTimings& FTextureModel::GetLastRequestTimings() const
{
	return Impl->LastRequest;
}

int32 FTextureModel::GetNumPickerSlices() const
{
	return IsValid() ? Impl->Model->SkinSpace.NumSlices : 0;
}

double FTextureModel::GetPickerSliceTint(EColorPicker Picker, int32 SliceIndex) const
{
	if (!IsValid())
	{
		return 0.0;
	}
	return UE::TextureSynthesis::GetPickerSliceTint(Picker == EColorPicker::LipColor ? Impl->Model->LipSpace : Impl->Model->SkinSpace, SliceIndex);
}

int32 FTextureModel::GetPickerSliceForTint(EColorPicker Picker, double Tint) const
{
	if (!IsValid())
	{
		return INDEX_NONE;
	}
	return UE::TextureSynthesis::GetPickerSliceForTint(Picker == EColorPicker::LipColor ? Impl->Model->LipSpace : Impl->Model->SkinSpace, Tint);
}

bool FTextureModel::GetPickerSlice(EColorPicker Picker, int32 SliceIndex, int32 Size, FImage& Out, FString& OutError) const
{
	using namespace TextureModelPrivate;
	if (!IsValid())
	{
		return Fail(TEXT("The texture model is not loaded."), OutError);
	}
	const FPickerSpace& Space = Picker == EColorPicker::LipColor ? Impl->Model->LipSpace : Impl->Model->SkinSpace;
	TArray<uint8> RGB8;
	if (!RenderPickerSlice(Space, SliceIndex, Size, RGB8, OutError))
	{
		return false;
	}
	Out.Init(Size, Size, ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	const TArrayView64<FColor> Pixels = Out.AsBGRA8();
	for (int64 Index = 0; Index < Pixels.Num(); ++Index)
	{
		Pixels[Index] = FColor(RGB8[Index * 3], RGB8[Index * 3 + 1], RGB8[Index * 3 + 2], 255);
	}
	return true;
}

bool FTextureModel::GetPickerSet(EColorPicker Picker, int32 Size, FColorPickerSet& Out, FString& OutError) const
{
	using namespace TextureModelPrivate;
	if (!IsValid())
	{
		return Fail(TEXT("The texture model is not loaded."), OutError);
	}
	FColorPickerSet Set;
	Set.Picker = Picker;
	Set.Size = Size;
	const int32 Slices = GetNumPickerSlices();
	Set.Slices.SetNum(Slices);
	Set.Tints.SetNum(Slices);
	for (int32 Slice = 0; Slice < Slices; ++Slice)
	{
		if (!GetPickerSlice(Picker, Slice, Size, Set.Slices[Slice], OutError))
		{
			return false;
		}
		Set.Tints[Slice] = GetPickerSliceTint(Picker, Slice);
	}
	Out = MoveTemp(Set);
	return true;
}

bool FTextureModel::GetPickerColor(EColorPicker Picker, int32 SliceIndex, double X, double Y, FColor& OutColor, FString& OutError) const
{
	using namespace TextureModelPrivate;
	if (!IsValid())
	{
		return Fail(TEXT("The texture model is not loaded."), OutError);
	}
	const FPickerSpace& Space = Picker == EColorPicker::LipColor ? Impl->Model->LipSpace : Impl->Model->SkinSpace;
	uint8 RGB[3] = {0, 0, 0};
	if (!UE::TextureSynthesis::GetPickerColor(Space, SliceIndex, PickerAppSliceSize, X, Y, RGB, OutError))
	{
		return false;
	}
	OutColor = FColor(RGB[0], RGB[1], RGB[2], 255);
	return true;
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
void Tests::SetImageWrapperHiddenForTests(bool bHidden)
{
	TextureModelPrivate::bImageWrapperHiddenForTests.store(bHidden);
}
#endif

namespace TextureModelPrivate
{
EHeadLayout ToHeadLayout(EStylizedTextureSynthesisHeadLayout Layout)
{
	switch (Layout)
	{
	case EStylizedTextureSynthesisHeadLayout::FNv1:
		return EHeadLayout::FNv1;
	case EStylizedTextureSynthesisHeadLayout::FNv2:
		return EHeadLayout::FNv2;
	default:
		return EHeadLayout::Auto;
	}
}

FString JoinNames(TConstArrayView<FName> Names)
{
	FString Joined;
	for (const FName Name : Names)
	{
		Joined += Joined.IsEmpty() ? Name.ToString() : TEXT(", ") + Name.ToString();
	}
	return Joined;
}

FString DescribeStruct(FConstStructView View)
{
	return View.GetScriptStruct() ? View.GetScriptStruct()->GetName() : FString(TEXT("none"));
}
}

FName FTextureModel::GetAlbedoOutputName()
{
	static const FName Name(StaticEnum<EStylizedTextureType>()->GetNameStringByValue(static_cast<int64>(EStylizedTextureType::Albedo)));
	return Name;
}

TArray<FName> FTextureModel::GetOutputNames()
{
	return UTextureSynthesisConfig::GetOutputNames(StaticEnum<EStylizedTextureType>());
}

bool FTextureModel::Load(TSharedPtr<const IResourceSource> Source, FConstStructView Options, FString& OutError)
{
	using namespace TextureModelPrivate;
	FStylizedTextureSynthesisOptions LoadOptions;
	if (Options.IsValid())
	{
		const FStylizedTextureSynthesisOptions* StylizedOptions = Options.GetPtr<const FStylizedTextureSynthesisOptions>();
		if (!StylizedOptions)
		{
			Clear();
			const FErrorLogScope ErrorLog(TEXT("Load"), Impl->LogName, OutError);
			return Fail(FString::Printf(TEXT("The stylized texture model takes FStylizedTextureSynthesisOptions options, not %s."), *DescribeStruct(Options)), OutError);
		}
		LoadOptions = *StylizedOptions;
	}
	const bool bLoaded = Source.IsValid() ? Load(Source.ToSharedRef(), FString(), OutError, ETextureModelSharing::Shared)
		: Load(FString(), OutError, ETextureModelSharing::Shared);
	if (!bLoaded)
	{
		return false;
	}
	Impl->ExpectedLayout = ToHeadLayout(LoadOptions.HeadLayout);
	// Prepared here, on the thread of the load, so that the first head does not upload the layout's GPU data on the game thread.
	const EHeadLayout PreparedLayout = Impl->ExpectedLayout == EHeadLayout::FNv2 ? EHeadLayout::FNv2 : EHeadLayout::FNv1;
	FString LayoutError;
	if (!PrepareLayout(PreparedLayout, LayoutError))
	{
		UE_LOGF(LogTextureSynthesis, Log, "Texture model '%ls': the %ls layout was not prepared; SetHeadMesh tries again: %ls", LogNameOf(Impl->LogName),
			LexToString(PreparedLayout), *LayoutError);
	}
	return true;
}

bool FTextureModel::SetHeadMesh(const FHeadMeshView& Mesh, FString& OutError)
{
	return SetHeadMesh(Mesh, Impl->ExpectedLayout, OutError);
}

TSharedPtr<FTextureRequestTask> FTextureModel::StartTextureSynthesisRequestAsync(
	FConstStructView Inputs,
	TConstArrayView<FName> Outputs,
	FString& OutError)
{
	return StartRequestFromInputs(Inputs, Outputs, /*bKeepOnGPU*/ false, OutError);
}

TSharedPtr<FTextureRequestTask> FTextureModel::StartGPUResidentRequestAsync(FConstStructView Inputs, TConstArrayView<FName> Outputs, FString& OutError)
{
	return StartRequestFromInputs(Inputs, Outputs, /*bKeepOnGPU*/ true, OutError);
}

TSharedPtr<FTextureRequestTask> FTextureModel::StartRequestFromInputs(FConstStructView Inputs, TConstArrayView<FName> Outputs, bool bKeepOnGPU, FString& OutError)
{
	using namespace TextureModelPrivate;
	const FErrorLogScope ErrorLog(TEXT("StartTextureSynthesisRequestAsync"), Impl->LogName, OutError);
	const TArray<FName> OutputNames = GetOutputNames();
	if (Outputs.IsEmpty())
	{
		Fail(FString::Printf(TEXT("The request names no output; the stylized texture model makes: %s."), *JoinNames(OutputNames)), OutError);
		return nullptr;
	}
	for (const FName Output : Outputs)
	{
		if (!OutputNames.Contains(Output))
		{
			Fail(FString::Printf(TEXT("The stylized texture model has no output '%s'; its outputs are: %s."), *Output.ToString(), *JoinNames(OutputNames)), OutError);
			return nullptr;
		}
	}
	const FStylizedTextureSynthesisInputs* StylizedInputs = Inputs.GetPtr<const FStylizedTextureSynthesisInputs>();
	if (!StylizedInputs)
	{
		Fail(FString::Printf(TEXT("The stylized texture model takes FStylizedTextureSynthesisInputs inputs, not %s."), *DescribeStruct(Inputs)), OutError);
		return nullptr;
	}
	if (!IsValid())
	{
		Fail(TEXT("The texture model is not loaded."), OutError);
		return nullptr;
	}

	// The colors are used as stored, also when no picker shows them; the skin color is projected to the palette later.
	const int32 LastFaceTexture = FMath::Max(GetNumCharacters() - 1, 0);
	FSynthesizeParams Params;
	Params.SkinColor = FColor(StylizedInputs->SkinColor.R, StylizedInputs->SkinColor.G, StylizedInputs->SkinColor.B, 255);
	Params.LipColor = FColor(StylizedInputs->LipColor.R, StylizedInputs->LipColor.G, StylizedInputs->LipColor.B, 255);
	Params.HFIndex = FMath::Clamp(StylizedInputs->FaceTextureIndex, 0, LastFaceTexture);
	Params.Resolution = GetTextureSize();
	return StartTexture(Params, OutError, bKeepOnGPU);
}

const void* FTextureModel::FindExtension(FName InExtensionName) const
{
	return InExtensionName == IStylizedTextureSynthesisModel::GetExtensionName() ? static_cast<const IStylizedTextureSynthesisModel*>(this) : nullptr;
}

bool FTextureModel::FinishRequest(FTextureRequestTask& Task, TMap<FName, FImage>& OutImages, FString& OutError)
{
	OutImages.Reset();
	FImage Image;
	if (!FinishTexture(Task, Image, OutError))
	{
		return false;
	}
	OutImages.Add(GetAlbedoOutputName(), MoveTemp(Image));
	return true;
}

bool FTextureModel::FinishGPUResidentRequest(FTextureRequestTask& Task, TMap<FName, FImage>& OutImages, TMap<FName, TSharedRef<const FTextureSynthesisGPUImage>>& OutGPUImages,
	FString& OutError)
{
	OutImages.Reset();
	OutGPUImages.Reset();
	FImage Image;
	TSharedPtr<const FTextureSynthesisGPUImage> GPUImage;
	if (!FinishTexture(Task, Image, GPUImage, OutError))
	{
		return false;
	}
	if (GPUImage.IsValid())
	{
		OutGPUImages.Add(GetAlbedoOutputName(), GPUImage.ToSharedRef());
	}
	else
	{
		OutImages.Add(GetAlbedoOutputName(), MoveTemp(Image));
	}
	return true;
}

bool FTextureModel::GetPickerPosition(EColorPicker Picker, const FColor& Color, FPickerPosition& OutPosition, FString& OutError) const
{
	using namespace TextureModelPrivate;
	if (!IsValid())
	{
		return Fail(TEXT("The texture model is not loaded."), OutError);
	}
	const FPickerSpace& Space = Picker == EColorPicker::LipColor ? Impl->Model->LipSpace : Impl->Model->SkinSpace;
	const uint8 RGB[3] = {Color.R, Color.G, Color.B};
	FPickerPositionMatch Match;
	if (!FindPickerPosition(Space, PickerAppSliceSize, RGB, Match, OutError))
	{
		return false;
	}
	FPickerPosition Position;
	Position.SliceIndex = Match.SliceIndex;
	Position.X = Match.X;
	Position.Y = Match.Y;
	Position.Color = FColor(Match.RGB[0], Match.RGB[1], Match.RGB[2], 255);
	Position.bExact = Match.SquaredByteDistance == 0;
	Position.Distance = FMath::Sqrt(static_cast<double>(Match.SquaredByteDistance));
	OutPosition = Position;
	return true;
}
}
