// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConcertCloudFileSharingService.h"
#include "ConcertLocalFileSharingService.h"
#include "ConcertPackageValidation.h"
#include "ConcertSyncSessionDatabase.h"
#include "ConcertSyncSessionTypes.h"
#include "ConcertWorkspaceData.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryReader.h"

namespace UE::ConcertSyncTests
{
	/** Tests that remotely supplied package names, extensions and file ids cannot reach the filesystem outside of their roots. */
	BEGIN_DEFINE_SPEC(FConcertPackageValidationSpec, "VirtualProduction.Concert.PackageValidation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		FString TestRoot;

		/** Traversal and malformed names that the remote package name check must reject. */
		TArray<FString> TraversalPackageNames;

		static FConcertPackageInfo MakePackageInfo(const FString& PackageName, const FString& Extension, EConcertPackageUpdateType UpdateType = EConcertPackageUpdateType::Saved)
		{
			FConcertPackageInfo PackageInfo;
			PackageInfo.PackageName = *PackageName;
			PackageInfo.PackageFileExtension = Extension;
			PackageInfo.PackageUpdateType = UpdateType;
			return PackageInfo;
		}
	END_DEFINE_SPEC(FConcertPackageValidationSpec);

	void FConcertPackageValidationSpec::Define()
	{
		using namespace UE::ConcertSyncCore::PackageValidation;

		BeforeEach([this]()
		{
			TestRoot = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir() / TEXT("ConcertPackageValidationTest"));
			IFileManager::Get().MakeDirectory(*TestRoot, /*Tree*/true);

			TraversalPackageNames = {
				TEXT("/Game/../../../../Public/arbitrary_file"),
				TEXT("/Game/.."),
				TEXT("/Game/../x"),
				TEXT("/Game/x/../../y"),
				TEXT("../x"),
				TEXT("/../x"),
				TEXT("/Game\\..\\x"),
				TEXT("\\Game\\x"),
				TEXT("/Game/x\\..\\..\\y"),
				TEXT("C:/x"),
				TEXT("C:\\Windows\\System32\\evil"),
				TEXT("/C:/x"),
				TEXT("/Game/C:/x"),
				TEXT("//server/share/x"),
				TEXT("/Game//x"),
				TEXT("/Game/x/"),
				TEXT("Game/x"),
				TEXT("/Game/x.uasset"),
				TEXT("/Game/x:stream"),
				TEXT("/Game/%2e%2e/../x"),
				TEXT("/Game"),
				TEXT("/Engine"),
				TEXT("/"),
			};
		});

		AfterEach([this]()
		{
			IFileManager::Get().DeleteDirectory(*TestRoot, /*RequireExists*/false, /*Tree*/true);
			IFileManager::Get().DeleteDirectory(*(FPaths::EngineIntermediateDir() / TEXT("ConcertPackageValidationTest")), /*RequireExists*/false, /*Tree*/true);
		});

		Describe("IsValidRemotePackageName", [this]()
		{
			It("Rejects traversal, absolute, drive letter and backslash names", [this]()
			{
				for (const FString& PackageName : TraversalPackageNames)
				{
					FString Reason;
					TestFalse(FString::Printf(TEXT("'%s' is rejected"), *PackageName), IsValidRemotePackageName(*PackageName, &Reason));
					TestFalse(FString::Printf(TEXT("'%s' has a reason"), *PackageName), Reason.IsEmpty());
				}
				TestFalse(TEXT("None is rejected"), IsValidRemotePackageName(NAME_None));
			});

			It("Accepts normal long package names", [this]()
			{
				TestTrue(TEXT("/Game/Maps/Foo"), IsValidRemotePackageName(TEXT("/Game/Maps/Foo")));
				TestTrue(TEXT("/Game/A"), IsValidRemotePackageName(TEXT("/Game/A")));
				TestTrue(TEXT("/Engine/Foo"), IsValidRemotePackageName(TEXT("/Engine/Foo")));
				TestTrue(TEXT("/Game/__ExternalActors__/Map/A/B/C0FFEE"), IsValidRemotePackageName(TEXT("/Game/__ExternalActors__/Map/A/B/C0FFEE")));
			});
		});

		Describe("IsValidRemotePackageInfo", [this]()
		{
			It("Rejects traversal package names", [this]()
			{
				for (const FString& PackageName : TraversalPackageNames)
				{
					TestFalse(FString::Printf(TEXT("'%s' is rejected"), *PackageName), IsValidRemotePackageInfo(MakePackageInfo(PackageName, FPackageName::GetAssetPackageExtension())));
				}
			});

			It("Rejects a rename to a traversal name", [this]()
			{
				FConcertPackageInfo PackageInfo = MakePackageInfo(TEXT("/Game/Foo"), FPackageName::GetAssetPackageExtension(), EConcertPackageUpdateType::Renamed);
				PackageInfo.NewPackageName = TEXT("/Game/../x");
				TestFalse(TEXT("Renamed to /Game/../x"), IsValidRemotePackageInfo(PackageInfo));

				PackageInfo.NewPackageName = TEXT("/Game/Bar");
				TestTrue(TEXT("Renamed to /Game/Bar"), IsValidRemotePackageInfo(PackageInfo));
			});

			It("Rejects extensions other than the asset and map package extensions", [this]()
			{
				const TArray<FString> BadExtensions = {
					TEXT("/../../evil.bat"),
					TEXT("/../../../../../../Public/evil.bat"),
					TEXT(".bat"),
					TEXT("uasset"),
					TEXT("umap"),
					TEXT(".uasset/../x"),
					TEXT(".uasset\\..\\x"),
					TEXT(".uasset:stream"),
					TEXT(".*"),
				};
				for (const FString& Extension : BadExtensions)
				{
					TestFalse(FString::Printf(TEXT("Extension '%s' is rejected"), *Extension), IsValidRemotePackageInfo(MakePackageInfo(TEXT("/Game/Foo"), Extension)));
				}
			});

			It("Rejects an out of range update type", [this]()
			{
				TestFalse(TEXT("Count"), IsValidRemotePackageInfo(MakePackageInfo(TEXT("/Game/Foo"), FPackageName::GetAssetPackageExtension(), EConcertPackageUpdateType::Count)));
				TestFalse(TEXT("200"), IsValidRemotePackageInfo(MakePackageInfo(TEXT("/Game/Foo"), FPackageName::GetAssetPackageExtension(), static_cast<EConcertPackageUpdateType>(200))));
			});

			It("Accepts normal package updates", [this]()
			{
				TestTrue(TEXT("/Game/Maps/Foo + .umap"), IsValidRemotePackageInfo(MakePackageInfo(TEXT("/Game/Maps/Foo"), FPackageName::GetMapPackageExtension())));
				TestTrue(TEXT("/Game/A + .uasset"), IsValidRemotePackageInfo(MakePackageInfo(TEXT("/Game/A"), FPackageName::GetAssetPackageExtension())));
				TestTrue(TEXT("Deleted with no extension"), IsValidRemotePackageInfo(MakePackageInfo(TEXT("/Game/A"), FString(), EConcertPackageUpdateType::Deleted)));
			});
		});

		Describe("IsPathUnderDirectory", [this]()
		{
			It("Rejects paths outside of the directory", [this]()
			{
				const FString SharedRoot = TestRoot / TEXT("Share");
				TestFalse(TEXT("Absolute path outside of the root"), IsPathUnderDirectory(TestRoot / TEXT("Outside.bin"), SharedRoot));
				TestFalse(TEXT("<root>/../x"), IsPathUnderDirectory(SharedRoot / TEXT("../x"), SharedRoot));
				TestFalse(TEXT("<root>/a/../../x"), IsPathUnderDirectory(SharedRoot / TEXT("a/../../x"), SharedRoot));
				TestFalse(TEXT("<root>\\..\\x"), IsPathUnderDirectory(SharedRoot + TEXT("\\..\\x"), SharedRoot));
				TestFalse(TEXT("<root>Sibling/x"), IsPathUnderDirectory(SharedRoot + TEXT("Sibling/x"), SharedRoot));
				TestFalse(TEXT("The root itself"), IsPathUnderDirectory(SharedRoot, SharedRoot));
				TestFalse(TEXT("Empty root"), IsPathUnderDirectory(SharedRoot / TEXT("x"), FString()));
				TestFalse(TEXT("Empty path"), IsPathUnderDirectory(FString(), SharedRoot));

				// More '..' than the path has directories, so it cannot be collapsed.
				FString UncollapsiblePath = SharedRoot;
				for (int32 Index = 0; Index < 64; ++Index)
				{
					UncollapsiblePath /= TEXT("..");
				}
				UncollapsiblePath /= TEXT("x");
				TestFalse(TEXT("Uncollapsible '..'"), IsPathUnderDirectory(UncollapsiblePath, SharedRoot));

#if !PLATFORM_WINDOWS
				// '\' is an ordinary character here, so "a\b" is one directory and the two '..' really leave the root.
				TestFalse(TEXT("<root>/a\\b/../../x"), IsPathUnderDirectory(SharedRoot / TEXT("a\\b/../../x"), SharedRoot));
#endif
			});

			It("Accepts paths inside the directory", [this]()
			{
				const FString SharedRoot = TestRoot / TEXT("Share");
				TestTrue(TEXT("<root>/<guid>"), IsPathUnderDirectory(SharedRoot / FGuid::NewGuid().ToString(), SharedRoot));
				TestTrue(TEXT("<root>/a/../b"), IsPathUnderDirectory(SharedRoot / TEXT("a/../b"), SharedRoot));
			});
		});

		Describe("TryGetContainedPackageFilename", [this]()
		{
			It("Resolves /Game and /Engine packages under their content directories", [this]()
			{
				FString Filename;
				if (TestTrue(TEXT("/Game/Foo converts"), TryGetContainedPackageFilename(TEXT("/Game/Foo"), FPackageName::GetAssetPackageExtension(), Filename)))
				{
					TestTrue(TEXT("/Game/Foo is under the project content directory"), FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Filename), FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir())));
					TestTrue(TEXT("/Game/Foo ends with .uasset"), Filename.EndsWith(FPackageName::GetAssetPackageExtension()));
				}
				if (TestTrue(TEXT("/Engine/Foo converts"), TryGetContainedPackageFilename(TEXT("/Engine/Foo"), FPackageName::GetAssetPackageExtension(), Filename)))
				{
					TestTrue(TEXT("/Engine/Foo is under the engine content directory"), FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Filename), FPaths::ConvertRelativePathToFull(FPaths::EngineContentDir())));
				}
				TestTrue(TEXT("Wildcard delete extension"), TryGetContainedPackageFilename(TEXT("/Game/Foo"), TEXT(".*"), Filename));
			});

			It("Rejects unmounted roots, traversal names and traversal extensions", [this]()
			{
				FString Filename;
				TestFalse(TEXT("Unmounted root"), TryGetContainedPackageFilename(TEXT("/ConcertNotMountedRoot/Foo"), FPackageName::GetAssetPackageExtension(), Filename));
				for (const FString& PackageName : TraversalPackageNames)
				{
					TestFalse(FString::Printf(TEXT("'%s' is rejected"), *PackageName), TryGetContainedPackageFilename(*PackageName, FPackageName::GetAssetPackageExtension(), Filename));
				}
				TestFalse(TEXT("Extension /../../../../../../Public/evil.bat"), TryGetContainedPackageFilename(TEXT("/Game/Foo"), TEXT("/../../../../../../Public/evil.bat"), Filename));
				TestFalse(TEXT("Extension \\..\\evil.bat"), TryGetContainedPackageFilename(TEXT("/Game/Foo"), TEXT("\\..\\evil.bat"), Filename));
				TestFalse(TEXT("Extension :stream"), TryGetContainedPackageFilename(TEXT("/Game/Foo"), TEXT(".uasset:stream"), Filename));
			});

			It("Keeps percent-encoded names inside the content directory", [this]()
			{
				// The grammar allows '%', and the filesystem does not decode it, so these are literal directory names.
				const TArray<FString> EncodedNames = { TEXT("/Game/%2e%2e/Foo"), TEXT("/Game/%2E%2E%2FFoo"), TEXT("/Game/%252e%252e/Foo") };
				for (const FString& PackageName : EncodedNames)
				{
					FString Filename;
					if (TestTrue(FString::Printf(TEXT("'%s' converts"), *PackageName), TryGetContainedPackageFilename(*PackageName, FPackageName::GetAssetPackageExtension(), Filename)))
					{
						TestTrue(FString::Printf(TEXT("'%s' stays under the project content directory"), *PackageName), FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Filename), FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir())));
					}
				}

				// A literal '.' is outside the grammar even when the separators around it are encoded.
				FString Filename;
				TestFalse(TEXT("'/Game/%5c..%5cFoo' is rejected"), TryGetContainedPackageFilename(TEXT("/Game/%5c..%5cFoo"), FPackageName::GetAssetPackageExtension(), Filename));
			});
		});

		Describe("FConcertSyncSessionDatabase", [this]()
		{
			It("Refuses to write a package blob outside of the session's package directory", [this]()
			{
				const FString SessionPath = TestRoot / TEXT("Session");
				const FString EscapedBlobPathname = TestRoot / TEXT("escapedblob_1.upackage");

				TArray<uint8> PackageBytes;
				PackageBytes.SetNumZeroed(16);

				AddExpectedMessage(TEXT("Rejected package blob"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
				{
					FConcertSyncSessionDatabase SessionDatabase;
					if (!TestTrue(TEXT("Database opened"), SessionDatabase.Open(SessionPath)))
					{
						return;
					}

					FConcertSyncActivity PackageActivityBasePart;
					PackageActivityBasePart.EndpointId = FGuid::NewGuid();
					int64 ActivityId = 0;
					int64 PackageEventId = 0;

					// Session/Packages/game/../../.. resolves to TestRoot.
					FMemoryReader EscapingReader(PackageBytes);
					FConcertPackageDataStream EscapingStream{ &EscapingReader, PackageBytes.Num(), &PackageBytes };
					const FConcertPackageInfo EscapingInfo = MakePackageInfo(TEXT("/Game/../../../EscapedBlob"), FPackageName::GetAssetPackageExtension());
					TestFalse(TEXT("Traversal package activity is refused"), SessionDatabase.AddPackageActivity(PackageActivityBasePart, EscapingInfo, EscapingStream, ActivityId, PackageEventId));

					FMemoryReader ValidReader(PackageBytes);
					FConcertPackageDataStream ValidStream{ &ValidReader, PackageBytes.Num(), &PackageBytes };
					const FConcertPackageInfo ValidInfo = MakePackageInfo(TEXT("/Game/ValidBlob"), FPackageName::GetAssetPackageExtension());
					TestTrue(TEXT("Valid package activity is stored"), SessionDatabase.AddPackageActivity(PackageActivityBasePart, ValidInfo, ValidStream, ActivityId, PackageEventId));

					TestTrue(TEXT("Database closed"), SessionDatabase.Close());
				}

				TestFalse(TEXT("No blob was written at the escaped path"), IFileManager::Get().FileExists(*EscapedBlobPathname));

				const FString PackagesDir = SessionPath / TEXT("Packages");
				TArray<FString> FilesInTestRoot;
				IFileManager::Get().FindFilesRecursive(FilesInTestRoot, *TestRoot, TEXT("*.upackage"), /*Files*/true, /*Directories*/false);
				for (const FString& FoundFile : FilesInTestRoot)
				{
					TestTrue(FString::Printf(TEXT("'%s' is under the session package directory"), *FoundFile), FPaths::IsUnderDirectory(FoundFile, PackagesDir));
				}
				TestTrue(TEXT("The valid blob was written"), FilesInTestRoot.Num() == 1);
			});
		});

		Describe("FConcertLocalFileSharingService", [this]()
		{
			It("Does not open or delete files outside of its share", [this]()
			{
				const FString OutsideFile = TestRoot / TEXT("Outside.bin");
				if (!TestTrue(TEXT("Created the outside file"), FFileHelper::SaveStringToFile(TEXT("keep me"), *OutsideFile)))
				{
					return;
				}

				AddExpectedMessage(TEXT("Rejected reader"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 6);
				FString TraversalTargetFile;
				FString NonGuidShareFile;
				FString NestedGuidShareFile;
				{
					FConcertLocalFileSharingService FileSharingService(TEXT("ConcertPackageValidationTest"));

					// A real file next to the share, so a successful traversal would open and then delete it.
					TraversalTargetFile = FPaths::GetPath(FileSharingService.GetPath()) / TEXT("TraversalTarget.bin");
					if (!TestTrue(TEXT("Created the traversal target file"), FFileHelper::SaveStringToFile(TEXT("keep me"), *TraversalTargetFile)))
					{
						return;
					}

					TestFalse(TEXT("Reader for an absolute path outside of the share"), FileSharingService.CreateReader(OutsideFile).IsValid());
					TestFalse(TEXT("Reader for <share>/.. traversal"), FileSharingService.CreateReader(FileSharingService.GetPath() / TEXT("../TraversalTarget.bin")).IsValid());

					// The reported exploit sends a path such as C:/Windows/Temp/test.txt; it must be rejected however the platform resolves it.
					TestFalse(TEXT("Reader for the reported exploit path"), FileSharingService.CreateReader(TEXT("C:/Windows/Temp/test.txt")).IsValid());

					// Files inside the share that the service did not create, such as its own process list, must not be consumed (and deleted) either.
					NonGuidShareFile = FileSharingService.GetPath() / TEXT("NotAGuid.bin");
					NestedGuidShareFile = FileSharingService.GetPath() / TEXT("Nested") / FGuid::NewGuid().ToString();
					if (TestTrue(TEXT("Created the non-GUID share file"), FFileHelper::SaveStringToFile(TEXT("keep me"), *NonGuidShareFile))
						&& TestTrue(TEXT("Created the nested GUID share file"), FFileHelper::SaveStringToFile(TEXT("keep me"), *NestedGuidShareFile)))
					{
						TestFalse(TEXT("Reader for a non-GUID file in the share"), FileSharingService.CreateReader(NonGuidShareFile).IsValid());
						TestFalse(TEXT("Reader for a GUID file in a sub-directory of the share"), FileSharingService.CreateReader(NestedGuidShareFile).IsValid());
						TestFalse(TEXT("Reader for the active process list"), FileSharingService.CreateReader(FileSharingService.GetPath() / TEXT("ActiveProcesses.json")).IsValid());
					}

					FString PublishedFileId;
					FString PublishedText = TEXT("shared");
					TArray<uint8> PublishedBytes;
					PublishedBytes.Append(reinterpret_cast<const uint8*>(*PublishedText), PublishedText.Len() * sizeof(TCHAR));
					FMemoryReader PublishedReader(PublishedBytes);
					if (TestTrue(TEXT("Published a file into the share"), FileSharingService.Publish(PublishedReader, PublishedBytes.Num(), PublishedFileId)))
					{
						TestTrue(TEXT("Reader for a file inside the share"), FileSharingService.CreateReader(PublishedFileId).IsValid());
					}

					// Unlike Publish(FArchive&), CreateWriter returns an id that is not converted to a full path.
					FString WrittenFileId;
					bool bCreatedWrittenFile = false;
					{
						TSharedPtr<FArchive> Writer = FileSharingService.CreateWriter(WrittenFileId);
						bCreatedWrittenFile = Writer.IsValid();
					}
					if (TestTrue(TEXT("Created a file with CreateWriter"), bCreatedWrittenFile))
					{
						TestTrue(TEXT("Reader for a file created by CreateWriter"), FileSharingService.CreateReader(WrittenFileId).IsValid());
						TestFalse(TEXT("The file created by CreateWriter was consumed"), IFileManager::Get().FileExists(*WrittenFileId));
					}
				}

				TestTrue(TEXT("The outside file still exists"), IFileManager::Get().FileExists(*OutsideFile));
				TestTrue(TEXT("The traversal target file still exists"), IFileManager::Get().FileExists(*TraversalTargetFile));
				TestTrue(TEXT("The non-GUID share file still exists"), IFileManager::Get().FileExists(*NonGuidShareFile));
				TestTrue(TEXT("The nested GUID share file still exists"), IFileManager::Get().FileExists(*NestedGuidShareFile));
			});
		});

		Describe("FConcertCloudFileSharingService", [this]()
		{
			It("Does not open or delete files outside of its share", [this]()
			{
				const FString OutsideFile = TestRoot / TEXT("CloudOutside.bin");
				if (!TestTrue(TEXT("Created the outside file"), FFileHelper::SaveStringToFile(TEXT("keep me"), *OutsideFile)))
				{
					return;
				}

				AddExpectedMessage(TEXT("Rejected reader"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
				AddExpectedMessage(TEXT("Refused to delete"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);

				FConcertCloudFileSharingService FileSharingService(TEXT("ConcertPackageValidationTest"));
				FileSharingService.SetPath(TestRoot / TEXT("CloudShare"));
				FileSharingService.SetEnabled(true);

				TestFalse(TEXT("Reader for an absolute path outside of the share"), FileSharingService.CreateReader(OutsideFile).IsValid());
				TestFalse(TEXT("Reader for <share>/.. traversal"), FileSharingService.CreateReader(FileSharingService.GetPath() / TEXT("../") + FPaths::GetCleanFilename(OutsideFile)).IsValid());
				FileSharingService.Delete(OutsideFile);
				TestTrue(TEXT("The outside file still exists"), IFileManager::Get().FileExists(*OutsideFile));

				// A server-supplied path inside the share must not wipe a directory tree (e.g. every published package under <share>/Game).
				const FString ShareSubDirFile = FileSharingService.GetPath() / TEXT("Game/Published.uasset");
				if (TestTrue(TEXT("Created a published file in a share sub-directory"), FFileHelper::SaveStringToFile(TEXT("keep me"), *ShareSubDirFile)))
				{
					FileSharingService.Delete(FPaths::GetPath(ShareSubDirFile));
					TestTrue(TEXT("The share sub-directory file still exists"), IFileManager::Get().FileExists(*ShareSubDirFile));
				}

				// A challenge file (a single file inside the share) can still be deleted.
				FString ChallengeFileId;
				if (TestTrue(TEXT("Created a challenge file"), FileSharingService.CreateWriter(ChallengeFileId).IsValid()))
				{
					FileSharingService.Delete(ChallengeFileId);
					TestFalse(TEXT("The challenge file was deleted"), IFileManager::Get().FileExists(*ChallengeFileId));
				}

				FString PublishedFileId;
				TArray<uint8> PublishedBytes;
				PublishedBytes.SetNumZeroed(16);
				FMemoryReader PublishedReader(PublishedBytes);
				if (TestTrue(TEXT("Published a file into the share"), FileSharingService.Publish(PublishedReader, PublishedBytes.Num(), PublishedFileId)))
				{
					TestTrue(TEXT("Reader for a file inside the share"), FileSharingService.CreateReader(PublishedFileId).IsValid());
				}
			});
		});
	}
}
