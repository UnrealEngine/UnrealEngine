// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Serialization/PackageWriter.h"
#include "Serialization/PackageWriterToSharedBuffer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPackageWriterRecordsBulkDataPayloadInfoTest,
	"System.Core.Cooker.PackageWriterRecords.BulkDataPayloadInfo",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPackageWriterRecordsBulkDataPayloadInfoTest::RunTest(const FString& Parameters)
{
	const FName PackageName("/Temp/PackageWriterRecordsTest");
	const FName OtherPackageName("/Temp/PackageWriterRecordsTestOther");
	const FName FirstOwnerClass("FirstOwnerClass");
	const FName SecondOwnerClass("SecondOwnerClass");

	FPackageWriterToRecord RecordWriter;
	IPackageWriter& PackageWriter = RecordWriter;
	PackageWriter.BeginPackage(IPackageWriter::FBeginPackageInfo{ PackageName });
	PackageWriter.BeginPackage(IPackageWriter::FBeginPackageInfo{ OtherPackageName });

	IPackageWriter::FBulkDataPayloadInfo FirstPayloadInfo;
	FirstPayloadInfo.OwnerClass = FirstOwnerClass;
	FirstPayloadInfo.Tags.Emplace(TEXT("TagKey"), TEXT("TagValue"));
	PackageWriter.WriteBulkDataPayloadInfo(PackageName, MoveTemp(FirstPayloadInfo));

	IPackageWriter::FBulkDataPayloadInfo SecondPayloadInfo;
	SecondPayloadInfo.OwnerClass = SecondOwnerClass;
	PackageWriter.WriteBulkDataPayloadInfo(PackageName, MoveTemp(SecondPayloadInfo));

	IPackageWriter::FCommitPackageInfo CommitInfo;
	CommitInfo.PackageName = PackageName;
	CommitInfo.Status = IPackageWriter::ECommitStatus::Success;
	CommitInfo.WriteOptions = IPackageWriter::EWriteOptions::None;
	PackageWriter.CommitPackage(MoveTemp(CommitInfo));

	const TArray<IPackageWriter::FBulkDataPayloadInfo>& PayloadInfos = RecordWriter.SavedRecord.BulkDataPayloadInfos;
	if (TestEqual(TEXT("Every payload info written for the package is committed"), PayloadInfos.Num(), 2))
	{
		TestEqual(TEXT("Payload infos are committed in call order (first)"), PayloadInfos[0].OwnerClass, FirstOwnerClass);
		TestEqual(TEXT("Payload infos are committed in call order (second)"), PayloadInfos[1].OwnerClass, SecondOwnerClass);

		if (TestEqual(TEXT("The tags of a payload info are committed"), PayloadInfos[0].Tags.Num(), 1))
		{
			TestEqual(TEXT("The tag key is committed"), PayloadInfos[0].Tags[0].Key, FString(TEXT("TagKey")));
			TestEqual(TEXT("The tag value is committed"), PayloadInfos[0].Tags[0].Value, FString(TEXT("TagValue")));
		}

		TestTrue(TEXT("A payload info without tags commits no tags"), PayloadInfos[1].Tags.IsEmpty());
	}

	IPackageWriter::FCommitPackageInfo OtherCommitInfo;
	OtherCommitInfo.PackageName = OtherPackageName;
	OtherCommitInfo.Status = IPackageWriter::ECommitStatus::Success;
	OtherCommitInfo.WriteOptions = IPackageWriter::EWriteOptions::None;
	PackageWriter.CommitPackage(MoveTemp(OtherCommitInfo));

	TestTrue(TEXT("Payload info is only committed for the package it was written for"),
		RecordWriter.SavedRecord.BulkDataPayloadInfos.IsEmpty());

	return true;
}

#endif // WITH_AUTOMATION_TESTS
