// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "ResourceSource.h"
#include "Sha256.h"
#include "Stylization/LipCoverage.h"
#include "StylizedTextureSynthesisConfig.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Tests/TextureSynthesisTestHooks.h"
#include "TextureModel.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisSettings.h"
#include "TextureSynthesisTestModel.h"
#include "TextureSynthesisTestUtils.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#include <atomic>

/**
 * Tests of the TS config data asset (TextureSynthesisConfig.h): import and export, a failed import, the load order, the
 * shared model per asset, the load time, and the golden textures from the asset against the loose folder. Each test that
 * writes files does so in its own folder under Saved/TextureSynthesisConfigTests and deletes it at the end.
 */
namespace UE::TextureSynthesis::Tests
{
	/** The four characters of TextureSynthesis.Baseline, as 0-based HF indices. */
	static const int32 ConfigTestHFIndices[] = { 94, 15, 62, 19 };

	/** A new empty folder for one test, deleted when the object goes. */
	struct FConfigTestFolder
	{
		FString Path;

		FConfigTestFolder()
			: Path(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TextureSynthesisConfigTests") / FGuid::NewGuid().ToString()))
		{
			IFileManager::Get().MakeDirectory(*Path, true);
		}

		~FConfigTestFolder()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
		}
	};

	/** The files under Directory, relative to it with '/' separators, sorted. */
	static TArray<FString> ListFiles(const FString& Directory)
	{
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *Directory, TEXT("*"), /*Files*/ true, /*Directories*/ false);
		for (FString& File : Files)
		{
			FPaths::NormalizeFilename(File);
			File.RemoveFromStart(FPaths::ConvertRelativePathToFull(Directory) / TEXT(""));
		}
		Files.Sort();
		return Files;
	}

	/** A new transient config asset with every file under Directory imported; null with the reason when the import fails. */
	static TStrongObjectPtr<UTextureSynthesisConfig> ImportTestConfig(const FString& Directory, FString& OutError, double* OutImportSeconds = nullptr)
	{
		TStrongObjectPtr<UTextureSynthesisConfig> Config(NewObject<UStylizedTextureSynthesisConfig>(GetTransientPackage(), NAME_None, RF_Transient));
		const double Start = FPlatformTime::Seconds();
		if (!Config->ImportModel(Directory, OutError))
		{
			return TStrongObjectPtr<UTextureSynthesisConfig>();
		}
		if (OutImportSeconds)
		{
			*OutImportSeconds = FPlatformTime::Seconds() - Start;
		}
		return Config;
	}

	/** SHA-256 of each FNv1 texture of the baseline characters, made by a private model of Source on the archetype head. */
	static bool MakeGoldenHashes(FAutomationTestBase& Test, const TSharedRef<const IResourceSource>& Source, const FHeadMesh& Head, TArray<FString>& OutHashes)
	{
		FTextureModel Model;
		FString Error;
		if (!TestTrueWithError(Test, FString::Printf(TEXT("The model loads from %s"), *Source->GetDescription()), Model.Load(Source, FString(), Error), Error)
			|| !TestTrueWithError(Test, TEXT("SetHeadMesh"), Model.SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error), Error))
		{
			return false;
		}
		// The colors of TextureSynthesis.Baseline.
		FColor SkinColor(ForceInit);
		FColor LipColor(ForceInit);
		if (!Test.TestTrue(TEXT("Skin picker color"), Model.GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, SkinColor, Error))
			|| !Test.TestTrue(TEXT("Lip picker color"), Model.GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, LipColor, Error)))
		{
			return false;
		}
		const FIntPoint Size = Model.GetTextureSize();
		for (const int32 HFIndex : ConfigTestHFIndices)
		{
			FSynthesizeParams Params;
			Params.SkinColor = SkinColor;
			Params.LipColor = LipColor;
			Params.HFIndex = HFIndex;
			Params.Resolution = Size;
			TArray<FColor> Pixels;
			Pixels.SetNumUninitialized(Size.X * Size.Y);
			if (!TestTrueWithError(Test, FString::Printf(TEXT("GetTexture %d"), HFIndex), Model.GetTexture(Pixels, Params, Error), Error))
			{
				return false;
			}
			OutHashes.Add(Sha256Hex(Pixels.GetData(), Pixels.Num() * Pixels.GetTypeSize()));
		}
		return true;
	}

	/** Median of the seconds of Count private loads of Source. */
	static double MeasureLoad(FAutomationTestBase& Test, const TSharedRef<const IResourceSource>& Source, int32 Count)
	{
		TArray<double> Seconds;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FTextureModel Model;
			FString Error;
			const double Start = FPlatformTime::Seconds();
			if (!TestTrueWithError(Test, FString::Printf(TEXT("The model loads from %s"), *Source->GetDescription()), Model.Load(Source, FString(), Error), Error))
			{
				return 0.0;
			}
			Seconds.Add(FPlatformTime::Seconds() - Start);
		}
		Seconds.Sort();
		return Seconds[Seconds.Num() / 2];
	}


	/**
	 * Forgets the default TS config asset and the default lip coverage for the scope of a test, as in a process that has
	 * resolved neither, and resolves the default asset again on the game thread at the end, also on an early return.
	 */
	struct FScopedDefaultConfigReset
	{
		FScopedDefaultConfigReset()
		{
			ResetDefaultConfig();
			Stylization::Tests::ResetDefaultLipCoverage();
		}

		~FScopedDefaultConfigReset()
		{
			if (!bRestored)
			{
				FString Error;
				Restore(Error);
			}
		}

		/** Resolves the default asset again; false with the reason when it does not resolve. */
		bool Restore(FString& OutError)
		{
			bRestored = true;
			return GetModelSource(nullptr, OutError).IsValid();
		}

		UE_NONCOPYABLE(FScopedDefaultConfigReset);

	private:
		bool bRestored = false;
	};

	/** Another source (the default TS config asset's) with its lip mask intact, without its manifest, or with one mask byte changed. */
	class FLipMaskTestSource final : public IResourceSource
	{
	public:
		enum class EMask : uint8
		{
			Intact,
			NoManifest,
			Damaged,
		};

		static constexpr const TCHAR* Description = TEXT("lip mask test source");

		FLipMaskTestSource(TSharedRef<const IResourceSource> InInner, EMask InMask)
			: Inner(MoveTemp(InInner))
			, Mask(InMask)
		{
		}

		virtual bool Exists(const FString& RelativePath) const override
		{
			return !(Mask == EMask::NoManifest && IsManifest(RelativePath)) && Inner->Exists(RelativePath);
		}

		virtual bool Read(const FString& RelativePath, TArray<uint8>& OutBytes, FString& OutError) const override
		{
			if (RelativePath.StartsWith(TEXT("LipMask/")))
			{
				++NumLipMaskReads;
			}
			if (Mask == EMask::NoManifest && IsManifest(RelativePath))
			{
				OutBytes.Reset();
				OutError = FString::Printf(TEXT("No file %s"), *DescribeFile(RelativePath));
				return false;
			}
			if (!Inner->Read(RelativePath, OutBytes, OutError))
			{
				return false;
			}
			if (Mask == EMask::Damaged && RelativePath.StartsWith(TEXT("LipMask/")) && RelativePath.EndsWith(TEXT(".png")) && !OutBytes.IsEmpty())
			{
				OutBytes.Last() ^= 0xff;
			}
			return true;
		}

		virtual FString GetDescription() const override
		{
			return Description;
		}

		virtual FString DescribeFile(const FString& RelativePath) const override
		{
			return FString::Printf(TEXT("%s:%s"), Description, *RelativePath);
		}

		virtual bool IsCurrent() const override
		{
			return bCurrent;
		}

		/** Reads of files under LipMask/ since the source was made. */
		int32 GetNumLipMaskReads() const
		{
			return NumLipMaskReads;
		}

		/** Marks the source as replaced, as a re-import does. */
		void MarkReplaced()
		{
			bCurrent = false;
		}

	private:
		static bool IsManifest(const FString& RelativePath)
		{
			return RelativePath == TEXT("LipMask/lips_manifest.json");
		}

		TSharedRef<const IResourceSource> Inner;
		EMask Mask;
		mutable std::atomic<int32> NumLipMaskReads{0};
		std::atomic<bool> bCurrent{true};
	};

	/** The console variable of the settings override. */
	static const TCHAR* const ModelSourceVariable = TEXT("TextureSynthesis.ModelSource");
}

/**
 * Import of the plugin's Resources folder, then export: the exported files equal the folder's byte for byte, the table
 * and the model info match the folder, and the entries that pay for it are compressed.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigRoundTripTest,
	"TextureSynthesis.Config.ImportExportRoundTrip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	const FString Resources = GetLooseResourcesForParity(*this);
	if (Resources.IsEmpty())
	{
		return true;
	}
	FString Error;
	double ImportSeconds = 0.0;
	const TStrongObjectPtr<UTextureSynthesisConfig> Config = ImportTestConfig(Resources, Error, &ImportSeconds);
	if (!TestTrue(FString::Printf(TEXT("The Resources folder imports: %s"), *Error), Config.IsValid()))
	{
		return false;
	}
	const TArray<FString> Files = ListFiles(Resources);
	TestEqual(TEXT("One entry per file of the folder"), Config->GetEntries().Num(), Files.Num());
	TestEqual(TEXT("The model version"), Config->GetModelVersion(), FString(TEXT("1.3-F")));

	FConfigTestFolder Folder;
	const double ExportStart = FPlatformTime::Seconds();
	if (!TestTrueWithError(*this, TEXT("The model exports"), Config->ExportModel(Folder.Path, Error), Error))
	{
		return false;
	}
	const double ExportSeconds = FPlatformTime::Seconds() - ExportStart;
	const TArray<FString> Exported = ListFiles(Folder.Path);
	TestTrue(FString::Printf(TEXT("The export holds the %d files of the folder (%d exported)"), Files.Num(), Exported.Num()), Exported == Files);
	int32 NumEqual = 0;
	for (const FString& File : Files)
	{
		TArray<uint8> Original;
		TArray<uint8> Copy;
		const bool bEqual = FFileHelper::LoadFileToArray(Original, *(Resources / File)) && FFileHelper::LoadFileToArray(Copy, *(Folder.Path / File)) && Original == Copy;
		TestTrue(FString::Printf(TEXT("%s round-trips byte for byte"), *File), bEqual);
		NumEqual += bEqual ? 1 : 0;
	}

	int64 Raw = 0;
	int64 Stored = 0;
	int32 Compressed = 0;
	int32 Chunked = 0;
	for (const FTextureSynthesisConfigEntry& Entry : Config->GetEntries())
	{
		Raw += Entry.RawSize;
		Stored += Entry.StoredSize;
		Compressed += Entry.Compression != ETextureSynthesisEntryCompression::None ? 1 : 0;
		TestTrue(FString::Printf(TEXT("%s is stored no larger than it is"), *Entry.Path), Entry.StoredSize <= Entry.RawSize);
		if (Entry.Compression == ETextureSynthesisEntryCompression::OodleChunks)
		{
			// Every chunk but the last holds ChunkSize bytes of the file, and the chunks fill the stored bytes.
			++Chunked;
			int64 ChunkStored = 0;
			for (const int32 Size : Entry.ChunkStoredSizes)
			{
				ChunkStored += Size;
			}
			const int64 NumChunks = Entry.ChunkSize > 0 ? (Entry.RawSize + Entry.ChunkSize - 1) / Entry.ChunkSize : 0;
			TestTrue(FString::Printf(TEXT("%s has a chunk table that fills its stored bytes"), *Entry.Path), NumChunks > 1 && NumChunks == Entry.ChunkStoredSizes.Num()
				&& NumChunks == Entry.ChunkCrc32s.Num() && ChunkStored == Entry.StoredSize);
		}
		else
		{
			TestTrue(FString::Printf(TEXT("%s has no chunk table"), *Entry.Path), Entry.ChunkSize == 0 && Entry.ChunkStoredSizes.IsEmpty() && Entry.ChunkCrc32s.IsEmpty());
		}
	}
	TestTrue(TEXT("Compression pays for some entries"), Compressed > 0 && Stored < Raw);
	TestTrue(TEXT("The files above 8 MiB that compress are stored in chunks"), Chunked > 0);
	AddInfo(FString::Printf(TEXT("TSConfig round trip: %d of %d files equal; %d entries, %d compressed (%d in chunks); %lld bytes raw, %lld stored (%.1f %%); import %.2f s, export %.2f s"),
		NumEqual, Files.Num(), Config->GetEntries().Num(), Compressed, Chunked, Raw, Stored, 100.0 * static_cast<double>(Stored) / static_cast<double>(FMath::Max<int64>(Raw, 1)),
		ImportSeconds, ExportSeconds));
	return true;
}

/** An import that fails, for a missing folder, an invalid model or a damaged config, leaves the asset as it was: same table, same source, same bytes. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigFailedImportTest,
	"TextureSynthesis.Config.FailedImportLeavesAssetUnchanged", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigFailedImportTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	FString Error;
	const TStrongObjectPtr<UTextureSynthesisConfig> Config = ImportTestConfig(Exported, Error);
	if (!TestTrue(FString::Printf(TEXT("The exported model imports: %s"), *Error), Config.IsValid()))
	{
		return false;
	}
	const TArray<FTextureSynthesisConfigEntry> EntriesBefore = Config->GetEntries();
	const TSharedPtr<const IResourceSource> SourceBefore = Config->GetResourceSource(Error);
	TArray<uint8> ConfigBefore;
	if (!TestTrue(TEXT("The source reads the config"), SourceBefore.IsValid() && SourceBefore->Read(TEXT("Config/texture_synthesis.json"), ConfigBefore, Error)))
	{
		return false;
	}

	// A folder with the config but without the linear model, and one whose config is not JSON.
	FConfigTestFolder Partial;
	FConfigTestFolder Damaged;
	if (!TestEqual(TEXT("The config copies into the partial folder"), IFileManager::Get().Copy(*(Partial.Path / TEXT("Config/texture_synthesis.json")),
			*(Exported / TEXT("Config/texture_synthesis.json"))), static_cast<uint32>(COPY_OK))
		|| !TestTrue(TEXT("The damaged config is written"), FFileHelper::SaveStringToFile(TEXT("{ not json"), *(Damaged.Path / TEXT("Config/texture_synthesis.json"))))
		|| !TestEqual(TEXT("The mask copies into the damaged folder"), IFileManager::Get().Copy(*(Damaged.Path / TEXT("Masks/dhi_skin_tone_1k.png")),
			*(Exported / TEXT("Masks/dhi_skin_tone_1k.png"))), static_cast<uint32>(COPY_OK)))
	{
		return false;
	}

	struct FFailedImportCase
	{
		const TCHAR* Key;
		FString Value;
		FString ExpectedError;
	};
	const FFailedImportCase Cases[] = {
		{ TEXT("an empty path"), FString(), TEXT("The folder path is empty.") },
		{ TEXT("a missing folder"), Partial.Path / TEXT("Missing"), FString::Printf(TEXT("%s/Missing is not a folder."), *Partial.Path) },
		{ TEXT("a folder without the linear model"), Partial.Path,
			FString::Printf(TEXT("The model in %s is not valid: Process config %s/Config/texture_synthesis.json: model.linear_model names a folder that does not exist: %s/LinearModel/HT_F_512"),
				*Partial.Path, *Partial.Path, *Partial.Path) },
		{ TEXT("a folder with a damaged config"), Damaged.Path,
			FString::Printf(TEXT("The model in %s is not valid: Process config %s/Config/texture_synthesis.json: The file is not a JSON object."), *Damaged.Path, *Damaged.Path) },
	};
	for (const FFailedImportCase& Case : Cases)
	{
		FString ImportError;
		const bool bImported = Config->ImportModel(Case.Value, ImportError);
		TestFalse(FString::Printf(TEXT("The import of %s fails"), Case.Key), bImported);
		TestEqual(FString::Printf(TEXT("The import of %s says why"), Case.Key), ImportError, Case.ExpectedError);

		bool bSameTable = Config->GetEntries().Num() == EntriesBefore.Num();
		for (int32 Index = 0; bSameTable && Index < EntriesBefore.Num(); ++Index)
		{
			const FTextureSynthesisConfigEntry& A = Config->GetEntries()[Index];
			const FTextureSynthesisConfigEntry& B = EntriesBefore[Index];
			bSameTable = A.Path == B.Path && A.RawSize == B.RawSize && A.StoredSize == B.StoredSize && A.Crc32 == B.Crc32 && A.Offset == B.Offset && A.Compression == B.Compression
				&& A.ChunkStoredSizes == B.ChunkStoredSizes && A.ChunkCrc32s == B.ChunkCrc32s;
		}
		TestTrue(FString::Printf(TEXT("After %s the table is unchanged"), Case.Key), bSameTable);
		FString SourceError;
		const TSharedPtr<const IResourceSource> SourceAfter = Config->GetResourceSource(SourceError);
		TestTrue(FString::Printf(TEXT("After %s the source is the same and current"), Case.Key), SourceAfter == SourceBefore && SourceBefore->IsCurrent());
		TArray<uint8> ConfigAfter;
		TestTrue(FString::Printf(TEXT("After %s the config reads the same bytes"), Case.Key), SourceBefore->Read(TEXT("Config/texture_synthesis.json"), ConfigAfter, SourceError)
			&& ConfigAfter == ConfigBefore);
	}
	return true;
}

/**
 * The load order: the override folder wins over any asset; a missing override folder and an empty asset are errors,
 * with no fallback; without an override the default source is the plugin's config asset.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigLoadOrderTest,
	"TextureSynthesis.Config.LoadOrder", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigLoadOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("An override is set for the process; the load order is not tested."));
		return true;
	}
	FString Error;
	const TSharedPtr<const IResourceSource> Default = GetModelSource(nullptr, Error);
	if (!TestTrue(FString::Printf(TEXT("The default source resolves: %s"), *Error), Default.IsValid()))
	{
		return false;
	}
	TestTrue(FString::Printf(TEXT("The default source is the plugin's config asset: %s"), *Default->GetDescription()),
		Default->GetDescription().StartsWith(TEXT("config asset /TextureSynthesis/DA_StylizedTextureSynthesisConfig")));
	TestTrue(TEXT("The default source has no loose files"), Default->GetLocalFilePath(FString()).IsEmpty());
	TestTrue(TEXT("The default source is the same object on the next call"), GetModelSource(nullptr, Error) == Default);

	const UTextureSynthesisConfig* Empty = NewObject<UStylizedTextureSynthesisConfig>(GetTransientPackage(), NAME_None, RF_Transient);
	Error.Reset();
	TestFalse(TEXT("An empty asset gives no source"), GetModelSource(Empty, Error).IsValid());
	TestTrueWithError(*this, TEXT("An empty asset says why"), Error.Contains(TEXT("holds no model files")), Error);
	const FString Exported = ExportDefaultModelToTemp(*this);
	if (!Exported.IsEmpty())
	{
		const FScopedStringConsoleVariable Override(ModelSourceVariable, Exported);
		Error.Reset();
		const TSharedPtr<const IResourceSource> Overridden = GetModelSource(Empty, Error);
		TestTrue(FString::Printf(TEXT("The override folder wins over an asset: %s"), *Error), Overridden.IsValid() && !Overridden->GetLocalFilePath(FString()).IsEmpty());
	}
	{
		const FScopedStringConsoleVariable Override(ModelSourceVariable, FPaths::ProjectSavedDir() / TEXT("NoSuchTextureSynthesisModel"));
		AddExpectedError(TEXT("is not a folder"), EAutomationExpectedErrorFlags::Contains, 0);
		Error.Reset();
		TestFalse(TEXT("A missing override folder is an error, not a fallback to the asset"), GetModelSource(nullptr, Error).IsValid());
	}
	TestTrue(TEXT("Without the override the default asset is back"), GetModelSource(nullptr, Error) == Default);
	return true;
}

/**
 * The shared model is keyed by the asset: objects of one asset share one model, and a re-import drops it, so the next
 * object loads the new content while the older objects keep theirs, and the old source refuses to read.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigSharedModelTest,
	"TextureSynthesis.Config.ReimportDropsSharedModel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigSharedModelTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	// An asset of its own, so that the import does not change the asset of the other tests.
	UTextureSynthesisConfig* Config = NewObject<UStylizedTextureSynthesisConfig>(GetTransientPackage(), NAME_None, RF_Transient);
	const TStrongObjectPtr<UTextureSynthesisConfig> Keep(Config);
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The exported model imports"), Config->ImportModel(Exported, Error), Error))
	{
		return false;
	}
	const TSharedPtr<const IResourceSource> FirstSource = Config->GetResourceSource(Error);
	if (!TestTrue(FString::Printf(TEXT("The asset gives a source: %s"), *Error), FirstSource.IsValid()))
	{
		return false;
	}
	const int32 SharedBefore = FTextureModel::GetNumSharedModels();
	FTextureModel First;
	FTextureModel Second;
	TestTrueWithError(*this, TEXT("The first object loads"), First.Load(FirstSource.ToSharedRef(), FString(), Error, ETextureModelSharing::Shared), Error);
	TestTrueWithError(*this, TEXT("The second object loads"), Second.Load(Config->GetResourceSource(Error).ToSharedRef(), FString(), Error, ETextureModelSharing::Shared), Error);
	TestEqual(TEXT("Two objects of one asset share one model"), FTextureModel::GetNumSharedModels(), SharedBefore + 1);

	const double ReimportStart = FPlatformTime::Seconds();
	if (!TestTrueWithError(*this, TEXT("The asset imports again"), Config->ImportModel(Exported, Error), Error))
	{
		return false;
	}
	const double ReimportSeconds = FPlatformTime::Seconds() - ReimportStart;
	TestFalse(TEXT("The old source is stale"), FirstSource->IsCurrent());
	TestEqual(TEXT("The re-import dropped the shared model"), FTextureModel::GetNumSharedModels(), SharedBefore);
	TArray<uint8> Bytes;
	FString ReadError;
	TestFalse(TEXT("The old source reads nothing"), FirstSource->Read(TEXT("Config/texture_synthesis.json"), Bytes, ReadError));
	TestTrueWithError(*this, TEXT("The old source says why"), ReadError.Contains(TEXT("imported again")), ReadError);

	const TSharedPtr<const IResourceSource> NewSource = Config->GetResourceSource(Error);
	TestTrue(TEXT("The asset gives a new source"), NewSource.IsValid() && NewSource != FirstSource && NewSource->IsCurrent());
	FTextureModel Third;
	TestTrueWithError(*this, TEXT("A third object loads"), Third.Load(NewSource.ToSharedRef(), FString(), Error, ETextureModelSharing::Shared), Error);
	TestEqual(TEXT("The third object loads a new shared model"), FTextureModel::GetNumSharedModels(), SharedBefore + 1);
	TestTrue(TEXT("The older objects keep their model"), First.IsValid() && Second.IsValid() && First.GetNumCharacters() == Third.GetNumCharacters());
	AddInfo(FString::Printf(TEXT("TSConfig re-import %.2f s"), ReimportSeconds));
	return true;
}

/** Load time of the model from the default config asset and from its export to a loose folder (an earlier model archive file loaded in 0.24 s). */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigLoadTimeTest,
	"TextureSynthesis.Config.LoadTime", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigLoadTimeTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	FString Error;
	const TSharedPtr<const IResourceSource> Asset = GetModelSource(nullptr, Error);
	if (!TestTrue(FString::Printf(TEXT("The default source resolves: %s"), *Error), Asset.IsValid()))
	{
		return false;
	}
	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	const TSharedRef<const IResourceSource> Folder = MakeFolderResourceSource(Exported);

	// The first load of each warms the file cache, as the reference numbers were taken with the files in the page cache.
	const int32 Loads = 3;
	MeasureLoad(*this, Asset.ToSharedRef(), 1);
	MeasureLoad(*this, Folder, 1);
	const double AssetSeconds = MeasureLoad(*this, Asset.ToSharedRef(), Loads);
	const double FolderSeconds = MeasureLoad(*this, Folder, Loads);

	// Reading every entry alone: the payload reads, the CRC checks and the decompression without the model's parsing.
	const double ReadStart = FPlatformTime::Seconds();
	int64 ReadBytes = 0;
	const UTextureSynthesisConfig* Config = LoadObject<UTextureSynthesisConfig>(nullptr, TEXT("/TextureSynthesis/DA_StylizedTextureSynthesisConfig.DA_StylizedTextureSynthesisConfig"));
	if (TestNotNull(TEXT("The default asset loads"), Config))
	{
		for (const FTextureSynthesisConfigEntry& Entry : Config->GetEntries())
		{
			TArray<uint8> Bytes;
			TestTrueWithError(*this, FString::Printf(TEXT("%s reads"), *Entry.Path), Asset->Read(Entry.Path, Bytes, Error), Error);
			ReadBytes += Bytes.Num();
		}
	}
	const double ReadSeconds = FPlatformTime::Seconds() - ReadStart;
	AddInfo(FString::Printf(TEXT("TSConfig load (FTextureModel::Load, median of %d): asset %.2f s, folder %.2f s (earlier archive file: 0.24 s); every entry read %.2f s (%.1f MiB)"),
		Loads, AssetSeconds, FolderSeconds, ReadSeconds, static_cast<double>(ReadBytes) / (1024.0 * 1024.0)));
	return true;
}

/** The FNv1 textures of the baseline characters from the default config asset equal the ones from the loose folder, by SHA-256. Needs a GPU. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigGoldenTest,
	"TextureSynthesis.Config.GoldenHashesMatchFolder", EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigGoldenTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("The textures need a GPU; skipping."));
		return true;
	}
	const FString Resources = GetLooseResourcesForParity(*this);
	if (Resources.IsEmpty())
	{
		return true;
	}
	FHeadMesh Head;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}
	FString Error;
	const TSharedPtr<const IResourceSource> Asset = GetModelSource(nullptr, Error);
	if (!TestTrue(FString::Printf(TEXT("The default source resolves: %s"), *Error), Asset.IsValid()))
	{
		return false;
	}
	TArray<FString> AssetHashes;
	TArray<FString> FolderHashes;
	if (!MakeGoldenHashes(*this, Asset.ToSharedRef(), Head, AssetHashes) || !MakeGoldenHashes(*this, MakeFolderResourceSource(Resources), Head, FolderHashes))
	{
		return false;
	}
	TestTrue(TEXT("The textures from the asset equal the ones from the folder"), AssetHashes.Num() == UE_ARRAY_COUNT(ConfigTestHFIndices) && AssetHashes == FolderHashes);
	for (int32 Index = 0; Index < AssetHashes.Num(); ++Index)
	{
		AddInfo(FString::Printf(TEXT("TSConfig golden HF %d: asset %s, folder %s"), ConfigTestHFIndices[Index], *AssetHashes[Index],
			FolderHashes.IsValidIndex(Index) ? *FolderHashes[Index] : TEXT("none")));
	}
	return true;
}

/**
 * A Load of a source other than the default one on a task, before the game thread resolved the default config asset (the
 * state of a game at its first Load): it succeeds, and it leaves the default asset unresolved. The control: a Load of the
 * default source on a task in that state fails, because only the game thread resolves the default asset.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigExplicitSourceOnTaskTest,
	"TextureSynthesis.Config.ExplicitSourceLoadsOnTask", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigExplicitSourceOnTaskTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("An override is set for the process; the default source is the override folder, not tested."));
		return true;
	}
	// A wrapper, so that the explicit source is not the object that the default asset's resolution gives.
	FString Error;
	const TSharedPtr<const IResourceSource> AssetSource = GetDefaultModelSource(Error);
	if (!TestTrue(FString::Printf(TEXT("The default TS config asset gives a source: %s"), *Error), AssetSource.IsValid()))
	{
		return false;
	}
	const TSharedRef<const IResourceSource> Source = MakeShared<FLipMaskTestSource>(AssetSource.ToSharedRef(), FLipMaskTestSource::EMask::Intact);

	// The default lip coverage is reset too: a Load that still read the default coverage would only pass because an
	// earlier test or the editor startup had loaded it.
	FScopedDefaultConfigReset DefaultConfigReset;
	const bool bResetWorked = !IsDefaultConfigResolved() && !Stylization::Tests::IsDefaultLipCoverageLoaded();
	FTextureModel Model;
	FString LoadError;
	bool bLoaded = false;
	const bool bLoadedOnWorker = RunOnWorkers(*this, TEXT("The explicit source's load"), 1, [&Model, &Source, &LoadError, &bLoaded](int32)
	{
		bLoaded = Model.Load(Source, FString(), LoadError);
	});
	const bool bDefaultStillUnresolved = !IsDefaultConfigResolved();
	const bool bDefaultCoverageStillUnloaded = !Stylization::Tests::IsDefaultLipCoverageLoaded();

	AddExpectedMessage(TEXT("is not loaded yet, and it loads on the game thread only"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
	FTextureModel DefaultModel;
	FString DefaultError;
	bool bDefaultLoaded = true;
	const bool bDefaultLoadedOnWorker = RunOnWorkers(*this, TEXT("The default source's load"), 1, [&DefaultModel, &DefaultError, &bDefaultLoaded](int32)
	{
		bDefaultLoaded = DefaultModel.Load(FString(), DefaultError);
	});

	FString RestoreError;
	const bool bRestored = DefaultConfigReset.Restore(RestoreError);

	TestTrue(TEXT("The reset leaves the default asset unresolved and the default lip coverage unloaded"), bResetWorked);
	TestTrue(TEXT("Both loads ran on a worker thread"), bLoadedOnWorker && bDefaultLoadedOnWorker);
	TestTrueWithError(*this, TEXT("The explicit source loads on a task"), bLoaded, LoadError);
	TestTrue(TEXT("The model of the explicit source is valid"), Model.IsValid());
	TestTrue(TEXT("The Load of the explicit source did not resolve the default asset"), bDefaultStillUnresolved);
	TestTrue(TEXT("The Load of the explicit source did not load the default lip coverage"), bDefaultCoverageStillUnloaded);
	TestFalse(TEXT("The default source does not load on a task before the game thread resolved it"), bDefaultLoaded);
	TestFalse(TEXT("The model of the default source is not valid"), DefaultModel.IsValid());
	TestEqual(TEXT("The default source's refusal"), DefaultError,
		FString(TEXT("Texture synthesis model (default TS config asset of the texture synthesis settings): The default TS config asset of the texture synthesis settings is not loaded yet, "
			"and it loads on the game thread only. Resolve it there first (UE::TextureSynthesis::GetModelSource or FTextureModel::Load).")));
	TestTrueWithError(*this, TEXT("The default asset resolves again on the game thread"), bRestored, RestoreError);
	return true;
}

/**
 * The setting does not cook the asset it names: it is Untracked, so the AssetManager rule for the primary asset
 * type stays the only opt-in. The plugin's asset is a primary asset of that type.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigCookOptInTest,
	"TextureSynthesis.Config.CookOptIn", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigCookOptInTest::RunTest(const FString& Parameters)
{
	// The saved asset carries its primary asset id in its registry tags, so an AssetManager rule finds it without loading
	// it. Read from the data gathered on disk, before anything here loads the asset: for a loaded asset the editor's
	// registry would make the tags from the object.
	const FSoftObjectPath DefaultAssetPath(TEXT("/TextureSynthesis/DA_StylizedTextureSynthesisConfig.DA_StylizedTextureSynthesisConfig"));
	// The registry may still be gathering; only this package's data is waited for.
	IAssetRegistry::GetChecked().WaitForPackage(DefaultAssetPath.GetLongPackageName());
	const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(DefaultAssetPath, /*bIncludeOnlyOnDiskAssets*/ true);
	TestTrue(TEXT("The asset registry has the default asset's data from disk"), AssetData.IsValid());
	TestEqual(TEXT("The saved primary asset type tag"), AssetData.GetTagValueRef<FString>(FPrimaryAssetId::PrimaryAssetTypeTag), UTextureSynthesisConfig::PrimaryAssetType.ToString());
	TestEqual(TEXT("The saved primary asset name tag"), AssetData.GetTagValueRef<FString>(FPrimaryAssetId::PrimaryAssetNameTag), FString(TEXT("DA_StylizedTextureSynthesisConfig")));

	const FProperty* Property = UTextureSynthesisSettings::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UTextureSynthesisSettings, DefaultConfig));
	TestTrue(TEXT("Default Config is Untracked"), Property && Property->HasMetaData(FSoftObjectPath::NAME_Untracked));
	TestTrue(TEXT("The primary asset type is TextureSynthesisConfig"), UTextureSynthesisConfig::PrimaryAssetType == FPrimaryAssetType(TEXT("TextureSynthesisConfig")));
	const UTextureSynthesisConfig* Config = LoadObject<UTextureSynthesisConfig>(nullptr, *DefaultAssetPath.ToString());
	if (TestNotNull(TEXT("The default asset loads"), Config))
	{
		const FPrimaryAssetId Id = Config->GetPrimaryAssetId();
		TestEqual(TEXT("The default asset's primary asset id"), Id.ToString(), FString(TEXT("TextureSynthesisConfig:DA_StylizedTextureSynthesisConfig")));
	}
	TestFalse(TEXT("The class default object is no primary asset"), GetDefault<UTextureSynthesisConfig>()->GetPrimaryAssetId().IsValid());
	return true;
}

/**
 * A private Load of a source other than the default one decodes that source's lip mask once: a second Load of the same
 * source reads no lip mask file, and a Load after the source was replaced reads it again. A source without the lip
 * manifest, or with a damaged mask, fails the Load with a reason that names the source, and the model stays not valid.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigExplicitSourceLipMaskTest,
	"TextureSynthesis.Config.ExplicitSourceLipMask", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigExplicitSourceLipMaskTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	const TSharedPtr<const IResourceSource> AssetSource = GetDefaultModelSourceOrSkip(*this);
	if (!AssetSource.IsValid())
	{
		return true;
	}

	const TSharedRef<FLipMaskTestSource> Source = MakeShared<FLipMaskTestSource>(AssetSource.ToSharedRef(), FLipMaskTestSource::EMask::Intact);
	FString Error;
	{
		FTextureModel First;
		const bool bFirst = First.Load(Source, FString(), Error);
		TestTrueWithError(*this, TEXT("The first Load of the source"), bFirst, Error);
	}
	const int32 ReadsAfterFirst = Source->GetNumLipMaskReads();
	{
		FTextureModel Second;
		const bool bSecond = Second.Load(Source, FString(), Error);
		TestTrueWithError(*this, TEXT("The second Load of the source"), bSecond, Error);
	}
	const int32 ReadsAfterSecond = Source->GetNumLipMaskReads();
	Source->MarkReplaced();
	{
		FTextureModel Third;
		const bool bThird = Third.Load(Source, FString(), Error);
		TestTrueWithError(*this, TEXT("The Load after the source was replaced"), bThird, Error);
	}
	const int32 ReadsAfterThird = Source->GetNumLipMaskReads();
	TestTrue(TEXT("The first Load reads the lip mask"), ReadsAfterFirst > 0);
	TestEqual(TEXT("The second Load reads no lip mask file"), ReadsAfterSecond, ReadsAfterFirst);
	TestEqual(TEXT("The Load after the source was replaced reads the lip mask again"), ReadsAfterThird, 2 * ReadsAfterFirst);

	struct FFailureCase
	{
		const TCHAR* Name;
		FLipMaskTestSource::EMask Mask;
		const TCHAR* ExpectedError;
	};
	const FFailureCase Cases[] = {
		{TEXT("No lip manifest"), FLipMaskTestSource::EMask::NoManifest,
			TEXT("The lip coverage of lip mask test source did not load: Could not read the lip manifest lip mask test source:LipMask/lips_manifest.json")},
		{TEXT("Damaged lip mask"), FLipMaskTestSource::EMask::Damaged,
			TEXT("The lip coverage of lip mask test source did not load: The lip mask checksum does not match its manifest.")},
	};
	for (const FFailureCase& Case : Cases)
	{
		FTextureModel Model;
		FString CaseError;
		const bool bLoaded = Model.Load(MakeShared<FLipMaskTestSource>(AssetSource.ToSharedRef(), Case.Mask), FString(), CaseError);
		TestFalse(FString::Printf(TEXT("%s: the Load fails"), Case.Name), bLoaded);
		TestFalse(FString::Printf(TEXT("%s: the model is not valid"), Case.Name), Model.IsValid());
		TestEqual(FString::Printf(TEXT("%s: the error"), Case.Name), CaseError, FString(Case.ExpectedError));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
