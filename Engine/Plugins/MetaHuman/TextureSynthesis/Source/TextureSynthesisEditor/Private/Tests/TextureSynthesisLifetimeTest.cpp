// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Async/TaskGraphInterfaces.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Math/RandomStream.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ResourceSource.h"
#include "StylizedTextureSynthesisConfig.h"
#include "Tests/TextureSynthesisTestHooks.h"
#include "TextureModel.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisSettings.h"
#include "TextureSynthesisTestModel.h"
#include "TextureSynthesisTestUtils.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/PackageReload.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

/**
 * Tests of what outlives a call: the config asset's sources while the game thread imports, clears, saves or reloads the
 * asset; the default model source while its override changes; a model load off the game thread before the image module
 * is found; and the requests still running when the module stops them.
 */
namespace UE::TextureSynthesis::Tests::Lifetime
{
	/** The file that every reader of a model reads first; small, so that the workers read it many times. */
	const TCHAR* const ConfigFile = TEXT("Config/texture_synthesis.json");

	/** The console variable of the settings override. */
	const TCHAR* const OverrideVariable = TEXT("TextureSynthesis.ModelSource");
}

/**
 * Workers make sources of a config asset and read through them while the game thread clears and imports it. Every
 * read gives the file's bytes or says that the content changed, and every refused source says that the asset is empty:
 * the table, the payload and the generation change in one step for the readers.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigReadsDuringImportTest, "TextureSynthesis.Config.ReadsDuringImport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigReadsDuringImportTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::Lifetime;

	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	TArray<uint8> Expected;
	if (!TestTrue(TEXT("The exported config file reads"), FFileHelper::LoadFileToArray(Expected, *(Exported / ConfigFile))))
	{
		return false;
	}
	UTextureSynthesisConfig* Config = NewObject<UStylizedTextureSynthesisConfig>(GetTransientPackage(), NAME_None, RF_Transient);
	const TStrongObjectPtr<UTextureSynthesisConfig> Keep(Config);
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The exported model imports"), Config->ImportModel(Exported, Error), Error))
	{
		return false;
	}

	// At most one task per worker: the start barrier waits for every task to run.
	const int32 NumWorkers = FMath::Clamp(FTaskGraphInterface::Get().GetNumWorkerThreads(), 1, 4);
	std::atomic<bool> bGameThreadDone{false};
	std::atomic<int32> NumReads{0};
	std::atomic<int32> NumStaleReads{0};
	std::atomic<int32> NumEmpty{0};
	TArray<FString> Unexpected;
	Unexpected.SetNum(NumWorkers);
	FString GameThreadError;
	bool bGameThreadSucceeded = true;
	RunOnWorkers(*this, TEXT("Reads during import"), NumWorkers, [&](int32 Index)
	{
		while (!bGameThreadDone.load() && Unexpected[Index].IsEmpty())
		{
			FString ReadError;
			const TSharedPtr<const IResourceSource> Source = Config->GetResourceSource(ReadError);
			if (!Source.IsValid())
			{
				NumEmpty += ReadError.Contains(TEXT("holds no model files")) ? 1 : 0;
				Unexpected[Index] = ReadError.Contains(TEXT("holds no model files")) ? FString() : TEXT("refused source: ") + ReadError;
				continue;
			}
			TArray<uint8> Bytes;
			if (Source->Read(ConfigFile, Bytes, ReadError))
			{
				++NumReads;
				Unexpected[Index] = Bytes == Expected ? FString() : FString::Printf(TEXT("read %d bytes that are not the file's %d"), Bytes.Num(), Expected.Num());
			}
			else
			{
				NumStaleReads += ReadError.Contains(TEXT("is not read, because the asset was imported again")) ? 1 : 0;
				Unexpected[Index] = ReadError.Contains(TEXT("is not read, because the asset was imported again")) ? FString() : TEXT("failed read: ") + ReadError;
			}
		}
	}, 180.0, [&]()
	{
		// An import over live content (the old content stays readable until the swap), a clear, and an import into the empty asset.
		bGameThreadSucceeded = Config->ImportModel(Exported, GameThreadError);
		Config->Clear();
		bGameThreadSucceeded &= Config->ImportModel(Exported, GameThreadError);
		bGameThreadDone = true;
	});
	TestTrueWithError(*this, TEXT("The clears and imports beside the readers"), bGameThreadSucceeded, GameThreadError);
	for (int32 Index = 0; Index < NumWorkers; ++Index)
	{
		TestTrue(FString::Printf(TEXT("Worker %d saw only the file, a stale source or an empty asset: %s"), Index, *Unexpected[Index]), Unexpected[Index].IsEmpty());
	}
	TestTrue(TEXT("The workers read the file"), NumReads.load() > 0);
	AddInfo(FString::Printf(TEXT("TSLifetime reads during import: %d reads, %d stale reads, %d refused sources of the empty asset"), NumReads.load(), NumStaleReads.load(),
		NumEmpty.load()));

	TArray<uint8> After;
	const TSharedPtr<const IResourceSource> Final = Config->GetResourceSource(Error);
	TestTrue(TEXT("The asset reads the file after the imports"), Final.IsValid() && Final->Read(ConfigFile, After, Error) && After == Expected);
	return true;
}

/**
 * A config asset saved to a package and reloaded (a package reload or revert): the sources of the old object become
 * stale, the default config forgets the old object, and the new object reads every file from disk in ranges, equal to
 * the folder's, also from two workers at once.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigSaveReloadTest, "TextureSynthesis.Config.SaveAndReload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigSaveReloadTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("An override is set for the process; the default asset is not used, not tested."));
		return true;
	}
	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	const FString PackageName = FString::Printf(TEXT("/Temp/TextureSynthesisConfigTests/TSConfig_%s"), *FGuid::NewGuid().ToString());
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());
	UPackage* Package = CreatePackage(*PackageName);
	UTextureSynthesisConfig* Config = NewObject<UStylizedTextureSynthesisConfig>(Package, TEXT("TSConfig"), RF_Public | RF_Standalone);
	TStrongObjectPtr<UTextureSynthesisConfig> OldConfig(Config);

	// The default config points at this asset for the test, so that its reload is the reload of the default asset.
	UTextureSynthesisSettings* Settings = GetMutableDefault<UTextureSynthesisSettings>();
	const TSoftObjectPtr<UTextureSynthesisConfig> PreviousDefault = Settings->DefaultConfig;
	UPackage* ReloadedPackage = nullptr;
	ON_SCOPE_EXIT
	{
		Settings->DefaultConfig = PreviousDefault;
		ResetDefaultConfig();
		FString RestoreError;
		GetModelSource(nullptr, RestoreError);
		// The reloaded package is detached from its file (its payload loaded) and left to the garbage collector, so that
		// the file can be deleted and nothing reads it afterwards.
		if (ReloadedPackage)
		{
			ResetLoaders(ReloadedPackage);
			ForEachObjectWithPackage(ReloadedPackage, [](UObject* Object)
			{
				Object->ClearFlags(RF_Standalone | RF_Public);
				return true;
			});
		}
		IFileManager::Get().Delete(*Filename, false, true, true);
	};

	FString Error;
	if (!TestTrueWithError(*this, TEXT("The exported model imports"), Config->ImportModel(Exported, Error), Error))
	{
		return false;
	}
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	if (!TestTrue(FString::Printf(TEXT("The package saves to %s"), *Filename), UPackage::SavePackage(Package, Config, *Filename, SaveArgs)))
	{
		return false;
	}
	Settings->DefaultConfig = TSoftObjectPtr<UTextureSynthesisConfig>(FSoftObjectPath(Config));
	ResetDefaultConfig();
	const TSharedPtr<const IResourceSource> OldSource = Config->GetResourceSource(Error);
	const TSharedPtr<const IResourceSource> OldDefault = GetModelSource(nullptr, Error);
	if (!TestTrueWithError(*this, TEXT("The saved asset is the default source"), OldSource.IsValid() && OldDefault == OldSource, Error))
	{
		return false;
	}

	TArray<FReloadPackageData> ToReload;
	ToReload.Emplace(Package, LOAD_None);
	TArray<UPackage*> Reloaded;
	ReloadPackages(ToReload, Reloaded, 1);
	if (!TestTrue(TEXT("The package reloads"), Reloaded.Num() == 1 && Reloaded[0] != nullptr && Reloaded[0] != Package))
	{
		return false;
	}
	ReloadedPackage = Reloaded[0];
	const UTextureSynthesisConfig* NewConfig = FindObject<UTextureSynthesisConfig>(Reloaded[0], TEXT("TSConfig"));
	if (!TestTrue(TEXT("The reloaded package holds a new asset object"), NewConfig != nullptr && NewConfig != OldConfig.Get()) || NewConfig == nullptr)
	{
		return false;
	}
	TestFalse(TEXT("The sources of the old object are stale"), OldSource->IsCurrent());
	TArray<uint8> Bytes;
	FString ReadError;
	TestFalse(TEXT("The old source reads nothing"), OldSource->Read(TEXT("Config/texture_synthesis.json"), Bytes, ReadError));
	TestTrueWithError(*this, TEXT("The old source says why"), ReadError.Contains(TEXT("reloaded")), ReadError);
	const TSharedPtr<const IResourceSource> NewDefault = GetModelSource(nullptr, Error);
	TestTrueWithError(*this, TEXT("The default source is the new object's"), NewDefault.IsValid() && NewDefault != OldDefault && NewDefault->IsCurrent()
		&& NewDefault == NewConfig->GetResourceSource(ReadError), Error);
	OldConfig.Reset();

	// Every file, read from disk in ranges, equals the folder's.
	TArray<FString> Paths;
	if (!TestTrueWithError(*this, TEXT("The new source lists its files"), NewDefault.IsValid() && NewDefault->GetFilePaths(Paths, Error), Error))
	{
		return false;
	}
	int32 NumEqual = 0;
	for (const FString& Path : Paths)
	{
		TArray<uint8> Original;
		const bool bEqual = FFileHelper::LoadFileToArray(Original, *(Exported / Path)) && NewDefault->Read(Path, Bytes, ReadError) && Bytes == Original;
		TestTrue(FString::Printf(TEXT("%s reads from disk as in the folder: %s"), *Path, *ReadError), bEqual);
		NumEqual += bEqual ? 1 : 0;
	}
	TestEqual(TEXT("Every file reads from disk as in the folder"), NumEqual, Paths.Num());

	// Two workers read the largest file from disk at once.
	FString Largest;
	int64 LargestSize = 0;
	for (const FTextureSynthesisConfigEntry& Entry : NewConfig->GetEntries())
	{
		if (Entry.RawSize > LargestSize)
		{
			Largest = Entry.Path;
			LargestSize = Entry.RawSize;
		}
	}
	TArray<uint8> LargestOriginal;
	FFileHelper::LoadFileToArray(LargestOriginal, *(Exported / Largest));
	bool bWorkerReads[2] = {false, false};
	RunOnWorkers(*this, TEXT("Ranged reads from disk"), 2, [&NewDefault, &Largest, &LargestOriginal, &bWorkerReads](int32 Index)
	{
		TArray<uint8> WorkerBytes;
		FString WorkerError;
		bWorkerReads[Index] = NewDefault->Read(Largest, WorkerBytes, WorkerError) && WorkerBytes == LargestOriginal;
	});
	TestTrue(FString::Printf(TEXT("Both workers read %s (%lld bytes) as in the folder"), *Largest, LargestSize), bWorkerReads[0] && bWorkerReads[1]);

	// A save of the reloaded package while two workers keep reading: PreSave waits for the reads from disk and makes the
	// payload resident, so every read, before and after, gives the file's bytes.
	std::atomic<bool> bSaved{false};
	bool bSaveSucceeded = false;
	FString WorkerFailures[2];
	int32 NumReadsDuringSave[2] = {0, 0};
	RunOnWorkers(*this, TEXT("Reads during a save"), 2, [&](int32 Index)
	{
		while (!bSaved.load() && WorkerFailures[Index].IsEmpty())
		{
			TArray<uint8> WorkerBytes;
			FString WorkerError;
			if (!NewDefault->Read(Largest, WorkerBytes, WorkerError) || WorkerBytes != LargestOriginal)
			{
				WorkerFailures[Index] = WorkerError.IsEmpty() ? TEXT("other bytes") : WorkerError;
			}
			++NumReadsDuringSave[Index];
		}
	}, 120.0, [&]()
	{
		UTextureSynthesisConfig* const MutableNew = const_cast<UTextureSynthesisConfig*>(NewConfig);
		bSaveSucceeded = UPackage::SavePackage(ReloadedPackage, MutableNew, *Filename, SaveArgs);
		bSaved = true;
	});
	TestTrue(TEXT("The reloaded package saves while workers read"), bSaveSucceeded);
	for (int32 Index = 0; Index < 2; ++Index)
	{
		TestTrue(FString::Printf(TEXT("Worker %d read the file's bytes during the save (%d reads): %s"), Index, NumReadsDuringSave[Index], *WorkerFailures[Index]),
			WorkerFailures[Index].IsEmpty());
	}
	return true;
}

/**
 * The default model source from many workers while the game thread switches the override between a folder and none:
 * every call gives a source, the folder or the default asset, and the override is read from a copy that the game thread
 * writes under a lock.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisDefaultSourceOverrideChangesTest, "TextureSynthesis.ModelSourceOverride.ChangesWhileWorkersRead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisDefaultSourceOverrideChangesTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::Lifetime;

	if (!GetModelSourceOverride().IsEmpty())
	{
		AddInfo(TEXT("An override is set for the process; not tested."));
		return true;
	}
	FString Error;
	const TSharedPtr<const IResourceSource> Default = GetModelSource(nullptr, Error);
	if (!TestTrueWithError(*this, TEXT("The default asset resolves on the game thread"), Default.IsValid(), Error))
	{
		return false;
	}
	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	// Restores the variable at the end; the switches set it directly.
	const FScopedStringConsoleVariable Override(OverrideVariable, FString());
	IConsoleVariable* const Variable = IConsoleManager::Get().FindConsoleVariable(OverrideVariable);
	if (!TestNotNull(TEXT("The console variable of the override exists"), Variable))
	{
		return false;
	}
	// At most one task per worker: the start barrier waits for every task to run.
	const int32 NumWorkers = FMath::Clamp(FTaskGraphInterface::Get().GetNumWorkerThreads(), 1, 4);
	constexpr int32 NumSwitches = 40;
	std::atomic<bool> bSwitched{false};
	std::atomic<int32> NumFolder{0};
	std::atomic<int32> NumAsset{0};
	TArray<FString> Failures;
	Failures.SetNum(NumWorkers);
	RunOnWorkers(*this, TEXT("Default source while the override changes"), NumWorkers, [&](int32 Index)
	{
		while (!bSwitched.load() && Failures[Index].IsEmpty())
		{
			FString SourceError;
			const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(SourceError);
			if (!Source.IsValid())
			{
				Failures[Index] = SourceError;
			}
			else if (Source->GetLocalFilePath(FString()).IsEmpty())
			{
				++NumAsset;
			}
			else
			{
				++NumFolder;
			}
		}
	}, 60.0, [&]()
	{
		for (int32 Switch = 0; Switch < NumSwitches; ++Switch)
		{
			Variable->Set(Switch % 2 == 0 ? *Exported : TEXT(""), ECVF_SetByCode);
			FPlatformProcess::SleepNoStats(0.002f);
		}
		Variable->Set(TEXT(""), ECVF_SetByCode);
		bSwitched = true;
	});
	for (int32 Index = 0; Index < NumWorkers; ++Index)
	{
		TestTrue(FString::Printf(TEXT("Worker %d always gets a source: %s"), Index, *Failures[Index]), Failures[Index].IsEmpty());
	}
	TestTrue(TEXT("The workers saw both the folder and the asset"), NumFolder.load() > 0 && NumAsset.load() > 0);
	TestTrue(TEXT("Without the override the default asset is back"), GetModelSource(nullptr, Error) == Default);
	AddInfo(FString::Printf(TEXT("TSLifetime default source: %d folder and %d asset results over %d switches"), NumFolder.load(), NumAsset.load(), NumSwitches));
	return true;
}

/**
 * A model load on a task when the image module is not found there (as before the game thread loaded it): the load fails
 * with a message that names the module, instead of asserting in the module manager.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLoadWithoutImageWrapperTest, "TextureSynthesis.Model.LoadOnTaskWithoutImageWrapper",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisLoadWithoutImageWrapperTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	const TSharedPtr<const IResourceSource> Source = GetDefaultModelSourceOrSkip(*this);
	if (!Source.IsValid())
	{
		return true;
	}
	SetImageWrapperHiddenForTests(true);
	ON_SCOPE_EXIT
	{
		SetImageWrapperHiddenForTests(false);
	};
	FTextureModel Model;
	bool bLoaded = true;
	FString LoadError;
	RunOnWorkers(*this, TEXT("Load on a task"), 1, [&Model, &Source, &bLoaded, &LoadError](int32)
	{
		bLoaded = Model.Load(Source.ToSharedRef(), FString(), LoadError);
	});
	SetImageWrapperHiddenForTests(false);
	TestFalse(TEXT("The load fails without the image module"), bLoaded);
	TestFalse(TEXT("The model is not valid"), Model.IsValid());
	TestTrueWithError(*this, TEXT("The load names the module"), LoadError.Contains(TEXT("The module ImageWrapper is not loaded")), LoadError);

	FString Error;
	TestTrueWithError(*this, TEXT("The same load succeeds with the module"), Model.Load(Source.ToSharedRef(), FString(), Error), Error);
	return true;
}

/**
 * The requests that are running when the module stops them (CancelRequestsInFlight, as before the engine exits): the
 * call returns once each has ended, the request ends with an error that says it was canceled (or with its image, when
 * it ended first), and a request started afterwards runs normally. Needs a GPU and a rendering thread.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisCancelRequestsTest, "TextureSynthesis.Async.CancelRequestsInFlight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisCancelRequestsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	if (!GIsThreadedRendering)
	{
		AddInfo(TEXT("Rendering is not threaded: StartTexture blocks and no request stays in flight; not tested."));
		return true;
	}
	FHeadMesh Head;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}
	const TSharedRef<FTextureModel> Model = MakeShared<FTextureModel>();
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The model loads"), Model->Load(FString(), Error), Error)
		|| !TestTrueWithError(*this, TEXT("SetHeadMesh"), Model->SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error), Error))
	{
		return false;
	}
	FSynthesizeParams Params;
	if (!TestTrue(TEXT("Picker colors"), Model->GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, Params.SkinColor, Error)
		&& Model->GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, Params.LipColor, Error)))
	{
		return false;
	}
	Params.HFIndex = 94;
	Params.Resolution = Model->GetTextureSize();

	// The first request bakes the head maps, so it is still running when the cancel comes.
	const TSharedPtr<FTextureRequestTask> Canceled = Model->StartTexture(Params, Error);
	if (!TestTrueWithError(*this, TEXT("StartTexture"), Canceled.IsValid(), Error))
	{
		return false;
	}
	const int32 NumCanceled = FTextureModel::CancelRequestsInFlight(60.0);
	TestTrue(TEXT("The cancel returns once the request has ended"), Canceled->IsDone());
	TestEqual(TEXT("No request is in flight after the cancel"), FTextureModel::GetNumRequestsInFlight(), 0);
	FImage Image;
	FString CancelError;
	const bool bFinished = Model->FinishTexture(*Canceled, Image, CancelError);
	TestTrue(FString::Printf(TEXT("The canceled request ends with its image or says it was canceled: %s"), *CancelError),
		bFinished || CancelError.Contains(TEXT("The texture request was canceled before")));
	AddInfo(FString::Printf(TEXT("TSLifetime cancel: %d request(s) canceled; the first request %s"), NumCanceled,
		bFinished ? TEXT("had ended first") : *CancelError));

	// A request started after the cancel runs normally, on later frames.
	const TSharedPtr<FTextureRequestTask> After = Model->StartTexture(Params, Error);
	if (!TestTrueWithError(*this, TEXT("StartTexture after the cancel"), After.IsValid(), Error))
	{
		return false;
	}
	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand([this, Model, After]()
	{
		if (!After->IsDone())
		{
			return false;
		}
		FImage AfterImage;
		FString AfterError;
		TestTrueWithError(*this, TEXT("The request after the cancel gives its image"), Model->FinishTexture(*After, AfterImage, AfterError), AfterError);
		TestEqual(TEXT("Its image has the texture size"), FIntPoint(AfterImage.SizeX, AfterImage.SizeY), Model->GetTextureSize());
		return true;
	}, [this]()
	{
		AddError(TEXT("The request after the cancel did not end within 60 s."));
		return true;
	}, 60.0f));
	return true;
}

/**
 * A stored entry of a config asset that is damaged on disk: every kind of entry (raw, one Oodle stream, Oodle chunks)
 * reads back its file, and a changed byte, a wrong size, a broken chunk table, a size beyond a reader's or an unknown
 * compression is refused with a message instead of reaching the decompressor.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigDamagedEntriesTest, "TextureSynthesis.Config.DamagedEntries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigDamagedEntriesTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	// Incompressible bytes stay raw; a repeating pattern compresses into one stream, or into chunks above 8 MiB.
	FRandomStream Random(20261125);
	TArray<uint8> Noise;
	Noise.SetNumUninitialized(4096);
	for (uint8& Byte : Noise)
	{
		Byte = static_cast<uint8>(Random.RandHelper(256));
	}
	const auto MakePattern = [](int32 Size)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Size);
		for (int32 Index = 0; Index < Size; ++Index)
		{
			Bytes[Index] = static_cast<uint8>((Index * 7) % 251);
		}
		return Bytes;
	};
	struct FKind
	{
		const TCHAR* Name;
		TArray<uint8> Raw;
		ETextureSynthesisEntryCompression Expected;
	};
	TArray<FKind> Kinds;
	Kinds.Add({TEXT("raw"), Noise, ETextureSynthesisEntryCompression::None});
	Kinds.Add({TEXT("one stream"), MakePattern(256 * 1024), ETextureSynthesisEntryCompression::Oodle});
	Kinds.Add({TEXT("chunks"), MakePattern(18 * 1024 * 1024), ETextureSynthesisEntryCompression::OodleChunks});
	for (FKind& Kind : Kinds)
	{
		FTextureSynthesisConfigEntry Entry;
		Entry.Path = FString::Printf(TEXT("Test/%s.bin"), Kind.Name);
		const TArray<uint8> Raw = Kind.Raw;
		const TArray<uint8> Stored = EncodeConfigEntryForTests(MoveTemp(Kind.Raw), Entry);
		TestEqual(FString::Printf(TEXT("The %s entry has its compression"), Kind.Name), Entry.Compression, Kind.Expected);
		TArray<uint8> Bytes;
		FString Error;
		TestTrueWithError(*this, FString::Printf(TEXT("The %s entry reads back its file"), Kind.Name), DecodeConfigEntryForTests(Entry, TArray<uint8>(Stored), Bytes, Error)
			&& Bytes == Raw, Error);

		// One changed byte in the middle of the stored bytes (in chunk 1 for the chunks).
		TArray<uint8> Damaged = Stored;
		const int32 DamagedIndex = Entry.Compression == ETextureSynthesisEntryCompression::OodleChunks ? Entry.ChunkStoredSizes[0] + 1 : Damaged.Num() / 2;
		Damaged[DamagedIndex] ^= 0x5a;
		Error.Reset();
		TestFalse(FString::Printf(TEXT("A changed byte of the %s entry is refused"), Kind.Name), DecodeConfigEntryForTests(Entry, MoveTemp(Damaged), Bytes, Error));
		const FString ExpectedDamage = Entry.Compression == ETextureSynthesisEntryCompression::OodleChunks
			? FString::Printf(TEXT("Test asset: entry %s is damaged (CRC32 of chunk 1 of %d does not match the table)."), *Entry.Path, Entry.ChunkStoredSizes.Num())
			: FString::Printf(TEXT("Test asset: entry %s is damaged (CRC32 "), *Entry.Path);
		TestTrue(FString::Printf(TEXT("The %s entry's damage is named: %s"), Kind.Name, *Error), Error.StartsWith(ExpectedDamage));
		TestTrue(FString::Printf(TEXT("A refused %s entry gives no bytes"), Kind.Name), Bytes.IsEmpty());

		TArray<uint8> Short = Stored;
		Short.Pop();
		Error.Reset();
		TestFalse(FString::Printf(TEXT("A short %s entry is refused"), Kind.Name), DecodeConfigEntryForTests(Entry, MoveTemp(Short), Bytes, Error));
		TestEqual(FString::Printf(TEXT("The short %s entry's error"), Kind.Name), Error, FString::Printf(TEXT("Test asset: entry %s holds %d stored bytes, the table says %lld."),
			*Entry.Path, Stored.Num() - 1, Entry.StoredSize));

		if (Entry.Compression == ETextureSynthesisEntryCompression::OodleChunks)
		{
			FTextureSynthesisConfigEntry BrokenTable = Entry;
			BrokenTable.ChunkStoredSizes[0] += 1;
			Error.Reset();
			TestFalse(TEXT("A chunk table that does not fill the stored bytes is refused"), DecodeConfigEntryForTests(BrokenTable, TArray<uint8>(Stored), Bytes, Error));
			TestTrue(FString::Printf(TEXT("The broken chunk table is named: %s"), *Error), Error.StartsWith(FString::Printf(TEXT("Test asset: entry %s has an invalid chunk table"), *Entry.Path)));
		}
		if (Entry.Compression != ETextureSynthesisEntryCompression::None)
		{
			FTextureSynthesisConfigEntry TooLarge = Entry;
			TooLarge.RawSize = static_cast<int64>(MAX_int32) + 1;
			Error.Reset();
			TestFalse(FString::Printf(TEXT("A %s entry larger than a reader takes is refused"), Kind.Name), DecodeConfigEntryForTests(TooLarge, TArray<uint8>(Stored), Bytes, Error));
			TestEqual(FString::Printf(TEXT("The too large %s entry's error"), Kind.Name), Error, FString::Printf(TEXT("Test asset: entry %s has %lld bytes, more than a reader takes."),
				*Entry.Path, TooLarge.RawSize));
		}
	}

	FTextureSynthesisConfigEntry Unknown;
	Unknown.Path = TEXT("Test/unknown.bin");
	TArray<uint8> UnknownStored = EncodeConfigEntryForTests(MakePattern(1024), Unknown);
	Unknown.Compression = static_cast<ETextureSynthesisEntryCompression>(7);
	TArray<uint8> Bytes;
	FString Error;
	TestFalse(TEXT("An unknown compression is refused"), DecodeConfigEntryForTests(Unknown, MoveTemp(UnknownStored), Bytes, Error));
	TestEqual(TEXT("The unknown compression's error"), Error, FString(TEXT("Test asset: entry Test/unknown.bin has the compression 7, which this build does not read.")));
	return true;
}

/**
 * A source of a config asset keeps the asset alive: with no other reference, the asset survives a garbage collection
 * while the source lives, and the source still reads; once the source is released, the asset is collected.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisConfigSourceKeepsAssetTest, "TextureSynthesis.Config.SourceKeepsAssetAlive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisConfigSourceKeepsAssetTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;
	using namespace UE::TextureSynthesis::Tests::Lifetime;

	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	TSharedPtr<const IResourceSource> Source;
	TWeakObjectPtr<UTextureSynthesisConfig> Weak;
	{
		TStrongObjectPtr<UTextureSynthesisConfig> Config(NewObject<UStylizedTextureSynthesisConfig>(GetTransientPackage(), NAME_None, RF_Transient));
		FString Error;
		if (!TestTrueWithError(*this, TEXT("The exported model imports"), Config->ImportModel(Exported, Error), Error))
		{
			return false;
		}
		Source = Config->GetResourceSource(Error);
		Weak = Config.Get();
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("The asset survives a garbage collection while its source lives"), Weak.IsValid());
	TArray<uint8> Bytes;
	FString Error;
	TestTrueWithError(*this, TEXT("The source still reads"), Source.IsValid() && Source->Read(ConfigFile, Bytes, Error), Error);
	Source.Reset();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("The asset is collected once its source is released"), Weak.IsValid());
	return true;
}

/**
 * Requests that outlive their usual order on one model object: two that overlap finish in the other order with the
 * pixels of GetTexture; one that runs across a Clear of its object still gives its image, but leaves no head maps; one
 * whose task and object are released before it ends finishes on its own. Needs a GPU.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisRequestLifetimesTest, "TextureSynthesis.Async.RequestLifetimes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisRequestLifetimesTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	struct FRun
	{
		FHeadMesh Head;
		FTextureModel Model;
		FTextureModel Cleared;
		FTextureModel Blocking;
		TSharedPtr<FTextureModel> Abandoned;
		FSynthesizeParams Params[2];
		TSharedPtr<FTextureRequestTask> Overlapping[2];
		TSharedPtr<FTextureRequestTask> AcrossClear;
	};
	const TSharedRef<FRun> Run = MakeShared<FRun>();
	const ETestHeadResult HeadResult = LoadTestHead(*this, Run->Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}
	Run->Abandoned = MakeShared<FTextureModel>();
	FString Error;
	for (FTextureModel* Model : {&Run->Model, &Run->Cleared, &Run->Blocking, Run->Abandoned.Get()})
	{
		if (!TestTrueWithError(*this, TEXT("A model loads"), Model->Load(FString(), Error, ETextureModelSharing::Shared), Error)
			|| !TestTrueWithError(*this, TEXT("SetHeadMesh"), Model->SetHeadMesh(Run->Head.GetView(), EHeadLayout::FNv1, Error), Error))
		{
			return false;
		}
	}
	const int32 HFIndices[2] = {94, 19};
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FSynthesizeParams& Params = Run->Params[Index];
		Run->Model.GetPickerColor(EColorPicker::SkinTone, 18, 0.42, 0.61, Params.SkinColor, Error);
		Run->Model.GetPickerColor(EColorPicker::LipColor, 18, 0.50, 0.50, Params.LipColor, Error);
		Params.HFIndex = HFIndices[Index];
		Params.Resolution = Run->Model.GetTextureSize();
		Run->Overlapping[Index] = Run->Model.StartTexture(Params, Error);
		if (!TestTrueWithError(*this, FString::Printf(TEXT("Overlapping StartTexture %d"), Index), Run->Overlapping[Index].IsValid(), Error))
		{
			return false;
		}
	}
	Run->AcrossClear = Run->Cleared.StartTexture(Run->Params[0], Error);
	if (!TestTrueWithError(*this, TEXT("StartTexture before the Clear"), Run->AcrossClear.IsValid(), Error))
	{
		return false;
	}
	Run->Cleared.Clear();
	{
		const TSharedPtr<FTextureRequestTask> Dropped = Run->Abandoned->StartTexture(Run->Params[1], Error);
		TestTrueWithError(*this, TEXT("StartTexture of the abandoned request"), Dropped.IsValid(), Error);
	}
	Run->Abandoned.Reset();

	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand([this, Run]()
	{
		if (!Run->Overlapping[0]->IsDone() || !Run->Overlapping[1]->IsDone() || !Run->AcrossClear->IsDone() || FTextureModel::GetNumRequestsInFlight() > 0)
		{
			return false;
		}
		for (int32 Index = 1; Index >= 0; --Index)
		{
			FImage Image;
			FString FinishError;
			if (!TestTrueWithError(*this, FString::Printf(TEXT("FinishTexture of overlapping request %d"), Index), Run->Model.FinishTexture(*Run->Overlapping[Index], Image, FinishError),
				FinishError))
			{
				continue;
			}
			TArray<FColor> Expected;
			Expected.SetNumUninitialized(Run->Params[Index].Resolution.X * Run->Params[Index].Resolution.Y);
			if (TestTrueWithError(*this, TEXT("GetTexture"), Run->Blocking.GetTexture(Expected, Run->Params[Index], FinishError), FinishError))
			{
				TestTrue(FString::Printf(TEXT("Overlapping request %d gives the pixels of GetTexture"), Index), Image.RawData.Num() == Expected.Num() * Expected.GetTypeSize()
					&& FMemory::Memcmp(Image.RawData.GetData(), Expected.GetData(), Image.RawData.Num()) == 0);
			}
		}
		FImage Image;
		FString ClearError;
		TestTrueWithError(*this, TEXT("The request that ran across a Clear gives its image"), Run->Cleared.FinishTexture(*Run->AcrossClear, Image, ClearError), ClearError);
		TestEqual(TEXT("Its image has the texture size"), FIntPoint(Image.SizeX, Image.SizeY), Run->Params[0].Resolution);
		TestFalse(TEXT("The cleared object takes no head maps from it"), Run->Cleared.AreHeadMapsCurrent());
		TestEqual(TEXT("No request is left in flight, the abandoned one included"), FTextureModel::GetNumRequestsInFlight(), 0);
		return true;
	}, [this]()
	{
		AddError(TEXT("The requests did not end within 120 s."));
		return true;
	}, 120.0f));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
