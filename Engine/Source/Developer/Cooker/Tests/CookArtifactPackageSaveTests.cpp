// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Containers/Utf8String.h"
#include "Cooker/CookArtifact.h"
#include "Cooker/CookInternalsAccess.h"
#include "Cooker/CookSavePackageContext.h"
#include "CookTestProject.h"
#include "Misc/ScopeLock.h"
#include "Serialization/CompactBinaryWriter.h"
#include "TestHarness.h"

namespace UE::Cook::Tests
{

static const FName GSaveAttachmentKey("meta.cookertests.save");
static const FName GSaveTestPackageA("/CookerTests/A");
static const FName GSaveTestPackageB("/CookerTests/B");

static TRefCountPtr<ICookArtifact> CreatePackageSaveArtifact(FCookDirector& Cooker);

// Registers an artifact with the cook servers created while it exists, and records what a cook asks of that artifact
// for each package: the call, and whether it comes with the archive context of the save.
struct FPackageSaveRecorder
{
	FPackageSaveRecorder() { Current = this; }
	~FPackageSaveRecorder() { Current = nullptr; }

	FString TakeCalls(FName PackageName)
	{
		FString Result;
		Calls.RemoveAndCopyValue(PackageName, Result);
		return Result;
	}

	void Record(const FCookPackageSave& Save, const TCHAR* Call)
	{
		Calls.FindOrAdd(Save.PackageName).Appendf(TEXT("%s%s "), Call, Save.ArchiveCookContext ? TEXT("+Archive") : TEXT(""));
	}

	bool bAttach = false;
	FName InvalidPackage;
	TMap<FName, FString> Calls;
	int32 NumCommittedAttachments = 0;
	int32 NumAttachmentKeyRequests = 0;

	static FPackageSaveRecorder* Current;
	FAutoCookArtifact Artifact{ &CreatePackageSaveArtifact };
};

FPackageSaveRecorder* FPackageSaveRecorder::Current = nullptr;

class FPackageSaveArtifact final : public ICookArtifact
{
public:
	explicit FPackageSaveArtifact(FPackageSaveRecorder& InRecorder) : Recorder(InRecorder) {}

	virtual FString GetArtifactName() const override { return "CookerTestsPackageSave"; }

	virtual void BeginPackageSave(FCookPackageSave& Save) override
	{
		Recorder.Record(Save, TEXT("Begin"));
	}

	virtual void EndPackageSave(FCookPackageSave& Save) override
	{
		Recorder.Record(Save, TEXT("End"));
		if (Recorder.bAttach)
		{
			FCbWriter Writer;
			Writer.BeginObject();
			Writer << "Package" << WriteToUtf8String<256>(Save.PackageName);
			Writer.EndObject();
			Save.Attachments.Add({ GSaveAttachmentKey, Writer.Save().AsObject() });
		}
	}

	virtual bool ValidatePackageSave(const FCookPackageSave& Save) override
	{
		Recorder.Record(Save, TEXT("Validate"));
		return Save.PackageName != Recorder.InvalidPackage;
	}

	virtual void CommitPackageSave(FCookPackageSave& Save, bool bSuccessful) override
	{
		Recorder.Record(Save, bSuccessful ? TEXT("Commit") : TEXT("CommitFailed"));
		Recorder.NumCommittedAttachments += Save.Attachments.Num();
	}

	virtual void GetIncrementalAttachmentKeys(TArray<FUtf8StringView>& OutKeys) const override
	{
		++Recorder.NumAttachmentKeyRequests;
	}

private:
	FPackageSaveRecorder& Recorder;
};

static TRefCountPtr<ICookArtifact> CreatePackageSaveArtifact(FCookDirector&)
{
	return new FPackageSaveArtifact(*FPackageSaveRecorder::Current);
}

TEST_CASE("Cooker::Artifacts::CalledForEachSavedPackage", "[Cooker]")
{
	FCookTestProject Project;
	Project.SaveAsset(TEXT("A"), 1, TEXT("B"));
	Project.SaveAsset(TEXT("B"), 1);

	FPackageSaveRecorder Recorder;
	REQUIRE(Project.Cook({ TEXT("A") }).Num() == 2);
	CHECK(Recorder.TakeCalls(GSaveTestPackageA) == TEXT("Begin+Archive End+Archive Validate Commit "));
	CHECK(Recorder.TakeCalls(GSaveTestPackageB) == TEXT("Begin+Archive End+Archive Validate Commit "));
	CHECK(Recorder.Calls.IsEmpty());

	// Packages that are not saved again are not the artifact's business, and the save of one is the save of that one only.
	REQUIRE(Project.Cook({ TEXT("A") }).IsEmpty());
	CHECK(Recorder.Calls.IsEmpty());
	CHECK(Recorder.NumAttachmentKeyRequests > 0);

	Project.SaveAsset(TEXT("B"), 2);
	REQUIRE(Project.Cook({ TEXT("A") }).Num() == 2);
	CHECK(Recorder.TakeCalls(GSaveTestPackageA) == TEXT("Begin+Archive End+Archive Validate Commit "));
	CHECK(Recorder.TakeCalls(GSaveTestPackageB) == TEXT("Begin+Archive End+Archive Validate Commit "));
}

TEST_CASE("Cooker::Artifacts::AttachmentsAreCommittedWithThePackage", "[Cooker]")
{
	FCookTestProject Project;
	Project.SaveAsset(TEXT("A"), 1, TEXT("B"));
	Project.SaveAsset(TEXT("B"), 1);

	FPackageSaveRecorder Recorder;
	Recorder.bAttach = true;
	REQUIRE(Project.Cook({ TEXT("A") }).Num() == 2);
	// Each save starts without the attachments of the one before it.
	CHECK(Recorder.NumCommittedAttachments == 2);

	FScopeLock Lock(&Project.Store.Lock);
	for (FName PackageName : { GSaveTestPackageA, GSaveTestPackageB })
	{
		INFO(TCHAR_TO_UTF8(*PackageName.ToString()));
		const FTestPackageStore::FPackage* Package = Project.Store.Packages.Find(PackageName);
		REQUIRE(Package);
		const FCbObject* Attachment = Package->Attachments.Find(GSaveAttachmentKey);
		REQUIRE(Attachment);
		CHECK(FUtf8String((*Attachment)["Package"].AsString()) == FUtf8String(WriteToUtf8String<256>(PackageName)));
	}
}

TEST_CASE("Cooker::Artifacts::FailedValidationFailsTheSave", "[Cooker]")
{
	FCookTestProject Project;
	Project.SaveAsset(TEXT("A"), 1, TEXT("B"));
	Project.SaveAsset(TEXT("B"), 1);

	{
		FPackageSaveRecorder Recorder;
		Recorder.InvalidPackage = GSaveTestPackageB;
		const TArray<FName> Committed = Project.Cook({ TEXT("A") });
		REQUIRE(Committed.Num() == 1);
		CHECK(Committed[0] == GSaveTestPackageA);
		CHECK(Recorder.TakeCalls(GSaveTestPackageA) == TEXT("Begin+Archive End+Archive Validate Commit "));
		CHECK(Recorder.TakeCalls(GSaveTestPackageB) == TEXT("Begin+Archive End+Archive Validate CommitFailed "));
	}

	// The package that failed is not taken for cooked by the next cook.
	const TArray<FName> Committed = Project.Cook({ TEXT("A") });
	REQUIRE(Committed.Num() == 1);
	CHECK(Committed[0] == GSaveTestPackageB);
}

} // namespace UE::Cook::Tests

#endif // WITH_LOW_LEVEL_TESTS
