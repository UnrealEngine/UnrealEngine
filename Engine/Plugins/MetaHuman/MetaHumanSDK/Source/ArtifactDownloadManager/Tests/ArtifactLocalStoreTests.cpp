// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Templates/UniquePtr.h"

#include "ArtifactDownloadManagerTestFixture.h"
#include "ArtifactDownloadManagerTypes.h"
#include "ArtifactLocalStore.h"

// Local store tests against a temp folder on the real disk.

namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate
{
using namespace UE::ArtifactDownloadManager::Tests;

const TCHAR* const ItemId = TEXT("mha-body-tracker");
const TCHAR* const PluginName = TEXT("MetaHumanAnimator");

/** Two hashes with different first 8 characters. */
const TCHAR* const ShaA = TEXT("9f86d081884c7d659a2feaa0c55ad015a3bf4f1b2b0b822cd15d6c15b0f00a08");
const TCHAR* const ShaB = TEXT("2c26b46b68ffc68ff99b453c1d30413413422d706483bfa0f98a5e886266e7ae");

IPlatformFile& Disk()
{
	return FPlatformFileManager::Get().GetPlatformFile();
}

bool SaveText(const FString& Path, const FString& Text)
{
	return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

/** The file's text, or empty when it cannot be read. */
FString LoadText(const FString& Path)
{
	FString Text;
	return FFileHelper::LoadFileToString(Text, *Path) ? Text : FString();
}

bool IsFile(const FString& Path)
{
	return Disk().FileExists(*Path);
}

[[nodiscard]] FArtifactRecord MakeRecord(const FString& Version, const int64 Size, const FString& Sha256)
{
	FArtifactRecord Record;
	Record.ItemId = ItemId;
	Record.Version = Version;
	Record.Size = Size;
	Record.Sha256 = Sha256;
	Record.PluginName = PluginName;
	Record.WrittenAt = FDateTime::UtcNow();
	return Record;
}
} // namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLocalStoreRecordTrustedTest,
    "ArtifactDownloadManager.LocalStore.RecordTrusted",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLocalStoreRecordTrustedTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate;

	const FTestFolder Store(TEXT("RecordTrusted"));
	const FString RecordPath = FArtifactLocalStore::RecordPath(Store.Target);

	TestFalse(TEXT("No record, nothing trusted"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target).IsSet());

	// Ten bytes in the target, and a record that says ten.
	SaveText(Store.Target, TEXT("0123456789"));
	if (!TestTrue(TEXT("Record written"), FArtifactLocalStore::WriteRecord(Store.Target, MakeRecord(TEXT("1.2.1"), 10, ShaA))))
	{
		return false;
	}
	TestFalse(TEXT("No temp file after the write"), IsFile(FArtifactLocalStore::RecordTempPath(Store.Target)));

	const TOptional<FArtifactRecord> Record = FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target);
	if (TestTrue(TEXT("Trusted with matching size and item id"), Record.IsSet()))
	{
		TestEqualSensitive(TEXT("Item id"), Record->ItemId, FString(ItemId));
		TestEqualSensitive(TEXT("Version"), Record->Version, FString(TEXT("1.2.1")));
		TestEqual(TEXT("Size"), Record->Size, static_cast<int64>(10));
		TestEqualSensitive(TEXT("Sha256"), Record->Sha256, FString(ShaA));
		TestEqualSensitive(TEXT("Plugin"), Record->PluginName, FString(PluginName));
	}

	TestFalse(TEXT("Not trusted for another item id"), FArtifactLocalStore::ReadTrustedRecord(TEXT("mha-face-tracker"), Store.Target).IsSet());

	SaveText(Store.Target, TEXT("0123456789A"));
	TestFalse(TEXT("Not trusted when the target has another size"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target).IsSet());

	Disk().DeleteFile(*Store.Target);
	TestFalse(TEXT("Not trusted without a target"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target).IsSet());

	SaveText(Store.Target, TEXT("0123456789"));
	SaveText(RecordPath, TEXT("hello"));
	TestFalse(TEXT("A record that cannot be read counts as missing"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target).IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLocalStoreCleanStaleTest, "ArtifactDownloadManager.LocalStore.CleanStale", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLocalStoreCleanStaleTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate;

	const FTestFolder Store(TEXT("CleanStale"));
	const FString RecordTempPath = FArtifactLocalStore::RecordTempPath(Store.Target);
	const FString OldPath = FArtifactLocalStore::OldPath(Store.Target);
	const FString PartA = FArtifactLocalStore::PartPath(Store.Target, ShaA);
	const FString PartB = FArtifactLocalStore::PartPath(Store.Target, ShaB);

	CheckResult(*this, TEXT("Nothing on disk"), FArtifactLocalStore::CleanStale(Store.Target, ShaA), EArtifactOutcome::Ok);

	SaveText(Store.Target, TEXT("0123456789"));
	TestTrue(TEXT("Record written"), FArtifactLocalStore::WriteRecord(Store.Target, MakeRecord(TEXT("1.2.1"), 10, ShaA)));
	SaveText(RecordTempPath, TEXT("half a record"));
	SaveText(OldPath, TEXT("old bytes"));
	Disk().SetReadOnly(*OldPath, true);
	SaveText(PartA, TEXT("part of A"));
	SaveText(PartB, TEXT("part of B"));

	CheckResult(*this, TEXT("Clean with a part to keep"), FArtifactLocalStore::CleanStale(Store.Target, ShaA), EArtifactOutcome::Ok);
	TestFalse(TEXT("Read-only old copy deleted"), IsFile(OldPath));
	TestFalse(TEXT("Stale record temp file deleted"), IsFile(RecordTempPath));
	TestFalse(TEXT("Part with another hash deleted"), IsFile(PartB));
	TestEqualSensitive(TEXT("Part with the kept hash stays"), LoadText(PartA), FString(TEXT("part of A")));
	TestEqualSensitive(TEXT("Target stays"), LoadText(Store.Target), FString(TEXT("0123456789")));
	TestTrue(TEXT("Record stays"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target).IsSet());

	// With no hash yet, every part stays.
	SaveText(PartB, TEXT("part of B"));
	SaveText(OldPath, TEXT("old bytes"));
	SaveText(RecordTempPath, TEXT("half a record"));
	CheckResult(*this, TEXT("Clean with no hash"), FArtifactLocalStore::CleanStale(Store.Target, FString()), EArtifactOutcome::Ok);
	TestFalse(TEXT("Old copy deleted with no hash"), IsFile(OldPath));
	TestFalse(TEXT("Record temp file deleted with no hash"), IsFile(RecordTempPath));
	TestTrue(TEXT("Both parts stay with no hash"), IsFile(PartA) && IsFile(PartB));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLocalStoreOldCopyBackTest, "ArtifactDownloadManager.LocalStore.OldCopyBack", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLocalStoreOldCopyBackTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate;

	const FTestFolder Store(TEXT("OldCopyBack"));
	const FString OldPath = FArtifactLocalStore::OldPath(Store.Target);

	// A swap that stopped after the target moved away.
	TestTrue(TEXT("Old copy saved"), SaveText(OldPath, TEXT("0123456789")));
	TestTrue(TEXT("Record saved"), FArtifactLocalStore::WriteRecord(Store.Target, MakeRecord(TEXT("1.2.1"), 10, ShaA)));
	TestFalse(TEXT("Not trusted without a target"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target).IsSet());

	if (CanHoldFilesOpen(*this))
	{
		TUniquePtr<IFileHandle> Held = HoldOpen(OldPath);
		if (TestTrue(TEXT("Old copy held open"), Held.IsValid()))
		{
			CheckResult(
			    *this, TEXT("Clean while the old copy is held open"), FArtifactLocalStore::CleanStale(Store.Target, ShaA), EArtifactOutcome::TargetInUse
			);
			Held.Reset();
			TestEqualSensitive(TEXT("Held old copy stays"), LoadText(OldPath), FString(TEXT("0123456789")));
		}
	}

	CheckResult(*this, TEXT("Clean puts the old copy back"), FArtifactLocalStore::CleanStale(Store.Target, ShaA), EArtifactOutcome::Ok);
	TestFalse(TEXT("No old copy left"), IsFile(OldPath));
	TestEqualSensitive(TEXT("Target has the old bytes"), LoadText(Store.Target), FString(TEXT("0123456789")));
	TestFalse(TEXT("Record deleted before the restore"), IsFile(FArtifactLocalStore::RecordPath(Store.Target)));
	TestFalse(TEXT("Nothing trusted after the restore"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target).IsSet());

	// With a target in place, the old copy is stale.
	TestTrue(TEXT("Stale old copy saved"), SaveText(OldPath, TEXT("older bytes")));
	CheckResult(*this, TEXT("Clean with a target"), FArtifactLocalStore::CleanStale(Store.Target, ShaA), EArtifactOutcome::Ok);
	TestFalse(TEXT("Stale old copy deleted"), IsFile(OldPath));
	TestEqualSensitive(TEXT("Target untouched"), LoadText(Store.Target), FString(TEXT("0123456789")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLocalStoreOtherFilesTest, "ArtifactDownloadManager.LocalStore.OtherFiles", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLocalStoreOtherFilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate;

	const FTestFolder Store(TEXT("OtherFiles"));

	// Named like ours, but not the target's: another file's part, and a part with a longer ending.
	const TArray<FString> OtherFiles = { Store.Folder / TEXT("Other.bin.2c26b46b.part"), Store.Target + TEXT(".download.part") };
	for (const FString& Path : OtherFiles)
	{
		SaveText(Path, TEXT("the user's own file"));
	}
	TestFalse(TEXT("No part found among the other files"), FArtifactLocalStore::HasPart(Store.Target, FString()));

	// One whole Get: clean, part, replace, clean.
	SaveText(Store.Target, TEXT("old bytes"));
	CheckResult(*this, TEXT("Clean before"), FArtifactLocalStore::CleanStale(Store.Target, ShaB), EArtifactOutcome::Ok);
	CheckResult(*this, TEXT("Prepare the part"), FArtifactLocalStore::PreparePart(Store.Target, ShaB, 9), EArtifactOutcome::Ok);
	SaveText(FArtifactLocalStore::PartPath(Store.Target, ShaB), TEXT("new bytes"));
	CheckResult(*this, TEXT("Replace"), FArtifactLocalStore::Replace(Store.Target, MakeRecord(TEXT("2.0.0"), 9, ShaB)), EArtifactOutcome::Ok);
	CheckResult(*this, TEXT("Clean after"), FArtifactLocalStore::CleanStale(Store.Target, ShaB), EArtifactOutcome::Ok);
	TestEqualSensitive(TEXT("Target replaced"), LoadText(Store.Target), FString(TEXT("new bytes")));
	TestTrue(TEXT("Record in place"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target).IsSet());

	for (const FString& Path : OtherFiles)
	{
		TestEqualSensitive(
		    *FString::Printf(TEXT("%s is left alone"), *FPaths::GetCleanFilename(Path)), LoadText(Path), FString(TEXT("the user's own file"))
		);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLocalStoreFolderInPlaceTest,
    "ArtifactDownloadManager.LocalStore.FolderInPlace",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLocalStoreFolderInPlaceTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate;

	AddExpectedErrorPlain(TEXT("Cannot delete"), EAutomationExpectedErrorFlags::Contains, 0);

	const FTestFolder Store(TEXT("FolderInPlace"));

	// A folder at the target. A verified part of another version is ready, and still cannot go in.
	{
		const FString Target = Store.Folder / TEXT("AtTarget.bin");
		const FString PartB = FArtifactLocalStore::PartPath(Target, ShaB);
		Disk().CreateDirectoryTree(*Target);
		SaveText(Target / TEXT("Inside.txt"), TEXT("the user's own file"));
		SaveText(PartB, TEXT("new bytes"));

		CheckResult(*this, TEXT("Folder at the target, clean"), FArtifactLocalStore::CleanStale(Target, ShaB), EArtifactOutcome::TargetNotWritable);
		CheckResult(
		    *this, TEXT("Folder at the target, replace"), FArtifactLocalStore::Replace(Target, MakeRecord(TEXT("2.0.0"), 9, ShaB)), EArtifactOutcome::TargetNotWritable
		);
		TestEqualSensitive(TEXT("Folder at the target: the part is kept"), LoadText(PartB), FString(TEXT("new bytes")));
		TestFalse(TEXT("Folder at the target: no record trusted"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Target).IsSet());
		TestTrue(TEXT("Folder at the target: the folder is left alone"), IsFile(Target / TEXT("Inside.txt")));
	}

	// A folder at the part.
	{
		const FString Target = Store.Folder / TEXT("AtPart.bin");
		const FString PartA = FArtifactLocalStore::PartPath(Target, ShaA);
		Disk().CreateDirectoryTree(*PartA);
		SaveText(PartA / TEXT("Inside.txt"), TEXT("the user's own file"));

		CheckResult(*this, TEXT("Folder at the part, clean"), FArtifactLocalStore::CleanStale(Target, ShaA), EArtifactOutcome::TargetNotWritable);
		CheckResult(*this, TEXT("Folder at the part, prepare"), FArtifactLocalStore::PreparePart(Target, ShaA, 10), EArtifactOutcome::TargetNotWritable);
		TestFalse(TEXT("Folder at the part: no part"), FArtifactLocalStore::HasPart(Target, ShaA));
		TestFalse(TEXT("Folder at the part: not deleted as a part"), FArtifactLocalStore::DeletePart(Target, ShaA));
		TestTrue(TEXT("Folder at the part: the folder is left alone"), IsFile(PartA / TEXT("Inside.txt")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLocalStorePartTest, "ArtifactDownloadManager.LocalStore.Part", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLocalStorePartTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate;

	const FTestFolder Store(TEXT("Part"));

	// The target's folder is not there yet.
	const FString Target = Store.Folder / TEXT("Sub/Deep/Model.bin");
	const FString PartA = FArtifactLocalStore::PartPath(Target, ShaA);

	const auto CheckResumeFrom = [this, &Target](const TCHAR* What, const int64 Expected)
	{
		const TValueOrError<int64, FArtifactError> Prepared = FArtifactLocalStore::PreparePart(Target, ShaA, 10);
		if (CheckResult(*this, What, Prepared, EArtifactOutcome::Ok))
		{
			TestEqual(What, Prepared.GetValue(), Expected);
		}
	};

	TestFalse(TEXT("No part before the folder exists"), FArtifactLocalStore::HasPart(Target, FString()));
	CheckResumeFrom(TEXT("No part starts from 0"), 0);
	TestTrue(TEXT("Folder created"), Disk().DirectoryExists(*FPaths::GetPath(Target)));
	TestFalse(TEXT("Prepare does not create the part"), IsFile(PartA));

	SaveText(PartA, TEXT("0123"));
	CheckResumeFrom(TEXT("A partial part resumes from its size"), 4);
	TestTrue(TEXT("Part found by its hash"), FArtifactLocalStore::HasPart(Target, ShaA));
	TestTrue(TEXT("Part found for any hash"), FArtifactLocalStore::HasPart(Target, FString()));
	TestFalse(TEXT("Part not found for another hash"), FArtifactLocalStore::HasPart(Target, ShaB));

	SaveText(PartA, TEXT("0123456789"));
	CheckResumeFrom(TEXT("A whole part resumes from its size"), 10);

	SaveText(PartA, TEXT("0123456789A"));
	CheckResumeFrom(TEXT("A part that is too big starts from 0"), 0);
	TestFalse(TEXT("A part that is too big is deleted"), IsFile(PartA));

	TestTrue(TEXT("Deleting a part that is not there is fine"), FArtifactLocalStore::DeletePart(Target, ShaA));
	SaveText(PartA, TEXT("0123"));
	TestTrue(TEXT("Part deleted"), FArtifactLocalStore::DeletePart(Target, ShaA));
	TestFalse(TEXT("Part gone"), IsFile(PartA));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLocalStoreReplaceTest, "ArtifactDownloadManager.LocalStore.Replace", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLocalStoreReplaceTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate;

	const FTestFolder Store(TEXT("Replace"));
	const FString PartA = FArtifactLocalStore::PartPath(Store.Target, ShaA);
	const FString PartB = FArtifactLocalStore::PartPath(Store.Target, ShaB);

	// First install: no target yet.
	SaveText(PartB, TEXT("old bytes"));
	if (!CheckResult(*this, TEXT("First replace"), FArtifactLocalStore::Replace(Store.Target, MakeRecord(TEXT("1.0.0"), 9, ShaB)), EArtifactOutcome::Ok))
	{
		return false;
	}
	TestEqualSensitive(TEXT("Target after the first replace"), LoadText(Store.Target), FString(TEXT("old bytes")));
	TestFalse(TEXT("Part gone after the first replace"), IsFile(PartB));

	// Over the old file, with an old copy left by a crash.
	SaveText(FArtifactLocalStore::OldPath(Store.Target), TEXT("older bytes"));
	SaveText(PartA, TEXT("new bytes!!"));
	if (!CheckResult(*this, TEXT("Second replace"), FArtifactLocalStore::Replace(Store.Target, MakeRecord(TEXT("1.2.1"), 11, ShaA)), EArtifactOutcome::Ok))
	{
		return false;
	}
	TestEqualSensitive(TEXT("Target after the second replace"), LoadText(Store.Target), FString(TEXT("new bytes!!")));
	TestFalse(TEXT("Part gone after the second replace"), IsFile(PartA));
	TestFalse(TEXT("No old copy"), IsFile(FArtifactLocalStore::OldPath(Store.Target)));
	TestFalse(TEXT("No record temp file"), IsFile(FArtifactLocalStore::RecordTempPath(Store.Target)));

	const TOptional<FArtifactRecord> Record = FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target);
	if (TestTrue(TEXT("Record trusted after the second replace"), Record.IsSet()))
	{
		TestEqualSensitive(TEXT("Record version"), Record->Version, FString(TEXT("1.2.1")));
		TestEqualSensitive(TEXT("Record sha256"), Record->Sha256, FString(ShaA));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FArtifactLocalStoreTargetInUseTest, "ArtifactDownloadManager.LocalStore.TargetInUse", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter
)

bool FArtifactLocalStoreTargetInUseTest::RunTest(const FString& Parameters)
{
	using namespace UE::ArtifactDownloadManager::LocalStoreTestPrivate;

	if (!CanHoldFilesOpen(*this))
	{
		return true;
	}

	const FTestFolder Store(TEXT("TargetInUse"));
	const FString OldPath = FArtifactLocalStore::OldPath(Store.Target);
	const FString PartA = FArtifactLocalStore::PartPath(Store.Target, ShaA);
	const FArtifactRecord NewRecord = MakeRecord(TEXT("1.2.1"), 11, ShaA);

	SaveText(Store.Target, TEXT("old bytes"));
	TestTrue(TEXT("Old record written"), FArtifactLocalStore::WriteRecord(Store.Target, MakeRecord(TEXT("1.0.0"), 9, ShaB)));
	SaveText(PartA, TEXT("new bytes!!"));

	// The target held open: nothing moves.
	{
		const TUniquePtr<IFileHandle> Held = HoldOpen(Store.Target);
		if (!TestTrue(TEXT("Target held open"), Held.IsValid()))
		{
			return false;
		}
		CheckResult(
		    *this, TEXT("Replace while the target is held open"), FArtifactLocalStore::Replace(Store.Target, NewRecord), EArtifactOutcome::TargetInUse
		);
	}
	TestEqualSensitive(TEXT("The part is kept"), LoadText(PartA), FString(TEXT("new bytes!!")));
	TestEqualSensitive(TEXT("The old target is still there"), LoadText(Store.Target), FString(TEXT("old bytes")));
	TestFalse(TEXT("No old copy"), IsFile(OldPath));
	const TOptional<FArtifactRecord> OldRecord = FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target);
	if (TestTrue(TEXT("The old record is still trusted"), OldRecord.IsSet()))
	{
		TestEqualSensitive(TEXT("The old record's version"), OldRecord->Version, FString(TEXT("1.0.0")));
	}

	// The part held open: the target moves away, the part cannot move in, the old file comes back.
	{
		const TUniquePtr<IFileHandle> Held = HoldOpen(PartA);
		if (!TestTrue(TEXT("Part held open"), Held.IsValid()))
		{
			return false;
		}
		CheckResult(*this, TEXT("Replace while the part is held open"), FArtifactLocalStore::Replace(Store.Target, NewRecord), EArtifactOutcome::TargetInUse);
	}
	TestEqualSensitive(TEXT("The old file is back"), LoadText(Store.Target), FString(TEXT("old bytes")));
	TestFalse(TEXT("No old copy left"), IsFile(OldPath));
	TestEqualSensitive(TEXT("The part is kept after the held part"), LoadText(PartA), FString(TEXT("new bytes!!")));

	// Only an old copy left by a crash, and the part held open: the old copy comes back as the target.
	TestTrue(TEXT("Old copy left by a crash"), Disk().MoveFile(*OldPath, *Store.Target));
	{
		const TUniquePtr<IFileHandle> Held = HoldOpen(PartA);
		if (!TestTrue(TEXT("Part held open with only an old copy"), Held.IsValid()))
		{
			return false;
		}
		CheckResult(
		    *this, TEXT("Replace with only an old copy and the part held open"), FArtifactLocalStore::Replace(Store.Target, NewRecord), EArtifactOutcome::TargetInUse
		);
	}
	TestEqualSensitive(TEXT("The old copy is back as the target"), LoadText(Store.Target), FString(TEXT("old bytes")));
	TestFalse(TEXT("No old copy left after the held part"), IsFile(OldPath));

	// Once the files are let go, the same part goes in.
	CheckResult(*this, TEXT("Replace once the files are closed"), FArtifactLocalStore::Replace(Store.Target, NewRecord), EArtifactOutcome::Ok);
	TestEqualSensitive(TEXT("Target is the new file"), LoadText(Store.Target), FString(TEXT("new bytes!!")));
	TestTrue(TEXT("Record trusted"), FArtifactLocalStore::ReadTrustedRecord(ItemId, Store.Target).IsSet());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
