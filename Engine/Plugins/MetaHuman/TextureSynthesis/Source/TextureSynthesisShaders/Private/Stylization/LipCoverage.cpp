// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Stylization/LipCoverage.h"

#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonSerializer.h"
#include "Stylization/LipCoveragePrivate.h"
#include "Tasks/Task.h"
#include "DistanceTransform.h"
#include "Sha256.h"
#include "StylizationLog.h"


namespace UE::TextureSynthesis::Stylization
{
namespace Private
{
constexpr int32 LipReferenceSize = 1024;
constexpr int32 MaskMax = 65535;

static bool FailLipCoverage(const FString& Message, FString& OutError)
{
	OutError = Message;
	return false;
}

/** The string field Name of Object, or an empty string when it is missing or not a string. */
static FString GetLipManifestString(const FJsonObject& Object, const TCHAR* Name)
{
	FString Value;
	return Object.TryGetStringField(Name, Value) ? Value : FString();
}

bool ReadContract(const TSharedPtr<FJsonObject>& Manifest, FString& OutPath, FString& OutSha256, FString& OutError)
{
	// assets.py load_lip_coverage: the manifest must declare the registered DHI coverage contract.
	const TSharedPtr<FJsonObject>* Mask = nullptr;
	if (!Manifest.IsValid() || !Manifest->TryGetObjectField(TEXT("mask"), Mask) || !Mask || !Mask->IsValid())
	{
		return FailLipCoverage(TEXT("The lip manifest has no mask entry."), OutError);
	}
	const FJsonObject& Entry = **Mask;
	double Normalization = 0.0;
	double BitDepth = 0.0;
	double Width = 0.0;
	double Height = 0.0;
	if (GetLipManifestString(*Manifest, TEXT("purpose")) != TEXT("opaque_lip_colour_coverage")
		|| GetLipManifestString(*Manifest, TEXT("preparation_version")) != TEXT("dhi-scalar-area-1")
		|| GetLipManifestString(Entry, TEXT("layout")) != TEXT("dhi")
		|| !Entry.TryGetNumberField(TEXT("normalization"), Normalization) || Normalization != MaskMax
		|| !Entry.TryGetNumberField(TEXT("bit_depth"), BitDepth) || BitDepth != 16
		|| GetLipManifestString(Entry, TEXT("mode")) != TEXT("I;16")
		|| !Entry.TryGetNumberField(TEXT("width"), Width) || Width != LipReferenceSize
		|| !Entry.TryGetNumberField(TEXT("height"), Height) || Height != LipReferenceSize)
	{
		return FailLipCoverage(TEXT("The lip mask must use the registered DHI coverage contract."), OutError);
	}
	OutSha256 = GetLipManifestString(Entry, TEXT("sha256")).ToLower();
	OutPath = GetLipManifestString(Entry, TEXT("path"));
	if (OutSha256.Len() != 64 || OutPath.IsEmpty())
	{
		return FailLipCoverage(TEXT("The lip manifest entry needs a path and a SHA-256."), OutError);
	}
	return true;
}

/** lip_colour.py LipCoverage.__init__: the signed distance from the half-coverage boundary and the maximum core radius. */
void BuildSignedDistance(FLipCoverage& Coverage)
{
	const int32 NumTexels = Coverage.Size.X * Coverage.Size.Y;
	TArray<uint8> Inside;
	TArray<uint8> Outside;
	Inside.SetNumUninitialized(NumTexels);
	Outside.SetNumUninitialized(NumTexels);
	for (int32 Index = 0; Index < NumTexels; ++Index)
	{
		Inside[Index] = Coverage.Coverage[Index] >= 0.5f ? 1 : 0;
		Outside[Index] = 1 - Inside[Index];
	}
	TArray<double> DistanceInside;
	TArray<double> DistanceOutside;
	ExactDistanceTransform(Inside, Coverage.Size, DistanceInside);
	ExactDistanceTransform(Outside, Coverage.Size, DistanceOutside);
	Coverage.SignedDistance.SetNumUninitialized(NumTexels);
	Coverage.MaximumCoreRadius = -TNumericLimits<float>::Max();
	for (int32 Index = 0; Index < NumTexels; ++Index)
	{
		const float C = Coverage.Coverage[Index];
		float Distance = 0.0f;
		if (C > 0.0f && C < 1.0f)
		{
			// An antialiased boundary texel locates the edge within its footprint. float32 minus 0.5, as numpy does.
			Distance = C - 0.5f;
		}
		else
		{
			// float64 in the app, cast to float32 at the end.
			const double Signed = Inside[Index] ? DistanceInside[Index] - 0.5 : 0.5 - DistanceOutside[Index];
			Distance = static_cast<float>(Signed);
		}
		Coverage.SignedDistance[Index] = Distance;
		Coverage.MaximumCoreRadius = FMath::Max(Coverage.MaximumCoreRadius, Distance);
	}
}
}

bool LoadLipCoverage(const IResourceSource& Source, const FString& MaskDirectory, FLipCoverage& OutCoverage, FString& OutError)
{
	using namespace Private;
	OutCoverage = FLipCoverage();
	const FString ManifestPath = CombineResourcePath(MaskDirectory, TEXT("lips_manifest.json"));
	FString ManifestText;
	FString ReadError;
	TSharedPtr<FJsonObject> Manifest;
	if (!ReadResourceText(Source, ManifestPath, ManifestText, ReadError) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), Manifest))
	{
		return FailLipCoverage(FString::Printf(TEXT("Could not read the lip manifest %s"), *Source.DescribeFile(ManifestPath)), OutError);
	}
	FString RelativePath;
	FString ExpectedSha256;
	if (!ReadContract(Manifest, RelativePath, ExpectedSha256, OutError))
	{
		return false;
	}
	// The manifest names the app's relative path; the plugin keeps the file next to the manifest.
	const FString MaskPath = CombineResourcePath(MaskDirectory, FPaths::GetCleanFilename(RelativePath));
	TArray<uint8> Bytes;
	if (!Source.Read(MaskPath, Bytes, ReadError))
	{
		return FailLipCoverage(FString::Printf(TEXT("Cannot read the bundled lip mask: %s"), *ReadError), OutError);
	}
	const FString Sha256 = Sha256Hex(Bytes);
	if (Sha256 != ExpectedSha256)
	{
		return FailLipCoverage(TEXT("The lip mask checksum does not match its manifest."), OutError);
	}
	// The module TextureSynthesisShaders loads ImageWrapper at startup (and StartDefaultLipCoverageLoad before its task),
	// so that this function may run on any thread, where the module manager does not load modules.
	IImageWrapperModule* ImageWrapper = FModuleManager::GetModulePtr<IImageWrapperModule>(TEXT("ImageWrapper"));
	if (!ImageWrapper)
	{
		return FailLipCoverage(TEXT("The module ImageWrapper is not loaded, and a thread other than the game thread cannot load it."), OutError);
	}
	FImage Image;
	if (!ImageWrapper->DecompressImage(Bytes.GetData(), Bytes.Num(), Image) || Image.Format != ERawImageFormat::G16
		|| Image.SizeX != LipReferenceSize || Image.SizeY != LipReferenceSize)
	{
		return FailLipCoverage(TEXT("The lip mask dimensions or bit depth are invalid."), OutError);
	}
	const TArrayView64<const uint16> Encoded = Image.AsG16();
	OutCoverage.Size = FIntPoint(Image.SizeX, Image.SizeY);
	OutCoverage.Coverage.SetNumUninitialized(Encoded.Num());
	bool bHasZero = false;
	bool bHasMax = false;
	for (int64 Index = 0; Index < Encoded.Num(); ++Index)
	{
		bHasZero |= Encoded[Index] == 0;
		bHasMax |= Encoded[Index] == MaskMax;
		// np.ascontiguousarray(encoded, dtype=np.float32) / 65535: a float32 division.
		OutCoverage.Coverage[Index] = static_cast<float>(Encoded[Index]) / 65535.0f;
	}
	if (!bHasZero || !bHasMax)
	{
		return FailLipCoverage(TEXT("The lip mask needs scalar coverage with an opaque core and exterior."), OutError);
	}
	OutCoverage.MaskSha256 = Sha256;
	OutCoverage.MaskFilename = FPaths::GetCleanFilename(MaskPath);
	BuildSignedDistance(OutCoverage);
	return true;
}

FString DefaultLipMaskDirectory()
{
	return TEXT("LipMask");
}

namespace Private
{
/**
 * The coverage of the default resource source, loaded once per content of that source: it serves only the source it was
 * decoded from while that source lives and is current, so that a re-import of the default config asset, or another
 * override folder, decodes the new mask.
 */
struct FDefaultCoverage
{
	UE::FMutex Lock;
	TWeakPtr<const IResourceSource> Source;
	TSharedPtr<const FLipCoverage> Coverage;
};

FDefaultCoverage& DefaultCoverage()
{
	static FDefaultCoverage Default;
	return Default;
}

/** The kept coverage when it was decoded from Source and Source is current. State.Lock must be held. */
TSharedPtr<const FLipCoverage> FindCurrentCoverage(const FDefaultCoverage& State, const TSharedPtr<const IResourceSource>& Source)
{
	return State.Coverage.IsValid() && State.Source.Pin() == Source && Source->IsCurrent() ? State.Coverage : nullptr;
}

/** Source is the default resource source when the caller resolved it already, or null to resolve it here. */
TSharedPtr<const FLipCoverage> GetOrLoadDefaultCoverage(const TSharedPtr<const IResourceSource>& ResolvedSource, FString& OutError)
{
	// Resolved before the lock: on the game thread the resolve may load the default config asset.
	const TSharedPtr<const IResourceSource> Source = ResolvedSource.IsValid() ? ResolvedSource : GetDefaultResourceSource(OutError);
	if (!Source.IsValid())
	{
		return nullptr;
	}
	FDefaultCoverage& State = DefaultCoverage();
	{
		UE::TUniqueLock Lock(State.Lock);
		if (const TSharedPtr<const FLipCoverage> Found = FindCurrentCoverage(State, Source))
		{
			return Found;
		}
	}
	// Decoded without the lock (about 65 ms), so that no thread waits behind another's decode for the lock. Two threads
	// may both decode one new source; the first coverage stored is kept, so that every model shares it.
	const TSharedRef<FLipCoverage> Loaded = MakeShared<FLipCoverage>();
	if (!LoadLipCoverage(*Source, DefaultLipMaskDirectory(), *Loaded, OutError))
	{
		return nullptr;
	}
	UE::TUniqueLock Lock(State.Lock);
	if (const TSharedPtr<const FLipCoverage> Found = FindCurrentCoverage(State, Source))
	{
		return Found;
	}
	// A source replaced meanwhile gets its coverage, but does not evict the current source's.
	if (!Source->IsCurrent())
	{
		return Loaded;
	}
	State.Source = Source;
	State.Coverage = Loaded;
	return Loaded;
}
}

namespace Private
{
/** The task of StartDefaultLipCoverageLoad: set, waited for and reset on the game thread only. */
UE::Tasks::FTask& DefaultCoverageTask()
{
	static UE::Tasks::FTask Task;
	return Task;
}
}

TSharedPtr<const FLipCoverage> GetDefaultLipCoverage(FString& OutError)
{
	// The game thread takes the background load's result rather than decoding a second copy beside it.
	if (IsInGameThread())
	{
		WaitForDefaultLipCoverageLoad();
	}
	return Private::GetOrLoadDefaultCoverage(nullptr, OutError);
}

void StartDefaultLipCoverageLoad()
{
	check(IsInGameThread());
	static bool bStarted = false;
	if (bStarted)
	{
		return;
	}
	bStarted = true;
	// The default source is resolved here, on the calling thread; the task reads the file and computes only. A task
	// that fails logs the reason and leaves the coverage unloaded, and the next GetDefaultLipCoverage tries again.
	FString Error;
	const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(Error);
	if (!Source.IsValid())
	{
		return;
	}
	// LoadLipCoverage looks the image module up, which finds it on the task once it is loaded.
	FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	UE_LOGF(LogTextureSynthesisStylization, Log, "The background load of the default lip coverage started (%ls)", *Source->GetDescription());
	Private::DefaultCoverageTask() = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Source]()
	{
		const double StartSeconds = FPlatformTime::Seconds();
		FString LoadError;
		if (!Private::GetOrLoadDefaultCoverage(Source, LoadError).IsValid())
		{
			UE_LOGF(LogTextureSynthesisStylization, Warning, "The background load of the default lip coverage failed: %ls", *LoadError);
			return;
		}
		UE_LOGF(LogTextureSynthesisStylization, Log, "The background load of the default lip coverage finished in %.1f ms", (FPlatformTime::Seconds() - StartSeconds) * 1000.0);
	});
}

void WaitForDefaultLipCoverageLoad()
{
	check(IsInGameThread());
	UE::Tasks::FTask& Task = Private::DefaultCoverageTask();
	if (Task.IsValid())
	{
		Task.Wait();
		// Released, so that the static holds no completed task until the exit.
		Task = UE::Tasks::FTask();
	}
}

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
void Tests::ResetDefaultLipCoverage()
{
	check(IsInGameThread());
	WaitForDefaultLipCoverageLoad();
	Private::FDefaultCoverage& State = Private::DefaultCoverage();
	UE::TUniqueLock Lock(State.Lock);
	State.Source.Reset();
	State.Coverage.Reset();
}

bool Tests::IsDefaultLipCoverageLoaded()
{
	Private::FDefaultCoverage& State = Private::DefaultCoverage();
	UE::TUniqueLock Lock(State.Lock);
	return State.Coverage.IsValid();
}
#endif
}
