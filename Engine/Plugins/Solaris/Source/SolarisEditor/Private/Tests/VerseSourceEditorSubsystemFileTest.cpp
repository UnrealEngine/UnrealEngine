// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseSourceEditorSubsystem.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Editor.h"
#include "VerseWorkspaceFolder.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace VerseSourceEditorSubsystemFileTests
{
	// The live subsystem the tools run on. A free function so the no-capture tool-call lambdas below can reach it.
	static UVerseSourceEditorSubsystem& GetVerseSourceEditorSubsystem()
	{
		return *GEditor->GetEditorSubsystem<UVerseSourceEditorSubsystem>();
	}

	const EAutomationTestFlags FileToolsTestFlags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;

	// The fixture tree is mounted here so the file tools -- which take virtual Verse paths and resolve them
	// via FPackageName -- can reach it. "/VerseSourceEditorSubsystemTest/a.verse" resolves to <Root>/a.verse.
	const TCHAR* const TestMountRoot = TEXT("/VerseSourceEditorSubsystemTest/");

	// Virtual Verse path for a fixture-relative path; "" stays "" (the project-root sentinel). A free
	// function so the no-capture tool-call lambdas below can use it without capturing the spec.
	static FString ToVirtualVersePath(const FString& RelativePath)
	{
		return RelativePath.IsEmpty() ? FString() : FString(TestMountRoot) + RelativePath;
	}

	// The own-package mount as ListFiles reports it: the mount root without the trailing '/' (a package path
	// carries no trailing slash), e.g. "/VerseSourceEditorSubsystemTest".
	static FString TestMountRootBare()
	{
		FString Bare = TestMountRoot;
		Bare.RemoveFromEnd(TEXT("/"));
		return Bare;
	}
}

// The file tools resolve virtual Verse paths against the subsystem's workspace root. Each test points that root
// at a fresh transient directory (via the test-only override) AND mounts that directory at TestMountRoot,
// seeds a known .verse / non-.verse fixture tree, runs the real tool method through a
// FScopedScriptExceptionCapture scope so RaiseScriptError is observable, and asserts on disk state. Tool-call
// path arguments are wrapped in ToVirtualVersePath(); fixture helpers keep raw filesystem-relative paths.
BEGIN_DEFINE_SPEC(FVerseSourceEditorSubsystemFileToolsSpec, "Solaris.VerseSourceEditorSubsystem.FileTools", VerseSourceEditorSubsystemFileTests::FileToolsTestFlags)

	FString Root;
	TUniquePtr<FScopedScriptExceptionCapture> ExceptionHandler;

	void WriteFixtureFile(const FString& RelativePath, const FString& Content)
	{
		const FString Absolute = FPaths::Combine(Root, RelativePath);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Absolute), /*Tree=*/ true);
		FFileHelper::SaveStringToFile(Content, *Absolute, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	void WriteFixtureBytes(const FString& RelativePath, const TArray<uint8>& Bytes)
	{
		const FString Absolute = FPaths::Combine(Root, RelativePath);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Absolute), /*Tree=*/ true);
		FFileHelper::SaveArrayToFile(Bytes, *Absolute);
	}

	bool FixtureFileExists(const FString& RelativePath) const
	{
		return IFileManager::Get().FileExists(*FPaths::Combine(Root, RelativePath));
	}

	bool FixtureDirExists(const FString& RelativePath) const
	{
		return IFileManager::Get().DirectoryExists(*FPaths::Combine(Root, RelativePath));
	}

	FString ReadFixtureFile(const FString& RelativePath) const
	{
		FString Out;
		FFileHelper::LoadFileToString(Out, *FPaths::Combine(Root, RelativePath));
		return Out;
	}

	void SetupFixture()
	{
		// AutomationTransientDir is relative to the process dir (leading "../"); the file tools resolve
		// against an absolute workspace root (the project's Content folder in production), so make it absolute.
		Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(
			FPaths::AutomationTransientDir(), TEXT("VerseSourceEditorSubsystemFileTools"), FGuid::NewGuid().ToString()));
		FPaths::NormalizeDirectoryName(Root);
		IFileManager::Get().MakeDirectory(*Root, /*Tree=*/ true);

		WriteFixtureFile(TEXT("a.verse"), TEXT("alpha\nhello world\ngamma\n"));
		WriteFixtureFile(TEXT("b.verse"), TEXT("HELLO there\nbeta\n"));
		WriteFixtureFile(TEXT("notes.txt"), TEXT("hello from txt\n"));
		WriteFixtureFile(TEXT("sub/c.verse"), TEXT("nested\n"));
		WriteFixtureFile(TEXT("verseonly/d.verse"), TEXT("vd\n"));
		WriteFixtureFile(TEXT("verseonly/deep/e.verse"), TEXT("ve\n"));
		WriteFixtureFile(TEXT("mixed/f.verse"), TEXT("mf\n"));
		WriteFixtureFile(TEXT("mixed/g.txt"), TEXT("mg\n"));

		// Mount the fixture tree so virtual paths resolve to it, then point the workspace root at the same
		// directory. Both must agree, or a resolved child's reported path won't match GetActiveWorkspaceRoot().
		FPackageName::RegisterMountPoint(VerseSourceEditorSubsystemFileTests::TestMountRoot, Root);
		VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceRootOverrideForTesting(Root);

		// Isolate the read-only mounts from any real project's workspace: an empty folder list means the second
		// resolver (R2) contributes nothing. Tests that exercise the mounts (the "workspace read access" Describe)
		// install fixture folders on top.
		VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceFoldersOverrideForTesting(TArray<FVerseWorkspaceFolder>());
	}

	void TeardownFixture()
	{
		VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceRootOverrideForTesting(FString());
		VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceFoldersOverrideForTesting(TOptional<TArray<FVerseWorkspaceFolder>>());
		// Unmount before the transient dir is deleted; the two-arg form removes exactly this root/content pair.
		FPackageName::UnRegisterMountPoint(VerseSourceEditorSubsystemFileTests::TestMountRoot, Root);
		if (!Root.IsEmpty())
		{
			IFileManager::Get().DeleteDirectory(*Root, /*RequireExists=*/ false, /*Tree=*/ true);
		}
		Root.Reset();
	}

	// Recreate (not Reset/destroy) so a test that asserts and then invokes another tool keeps capturing from
	// an empty slate. Destroying the handler unregisters its script-exception delegate, and because
	// CaptureErrorsIn touches no member state, the next call would run the tool with nothing capturing and the
	// following assertion would silently pass on a null handler.
	void ResetHandler()
	{
		ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
	}

	void ExpectNoException()
	{
		check(ExceptionHandler.IsValid());
		TestEqual(TEXT("No exception was raised"), ExceptionHandler->GetCapturedMessage(), FString());
		ResetHandler();
	}

	void ExpectExceptionContains(const FString& Fragment)
	{
		check(ExceptionHandler.IsValid());
		const FString Exception = ExceptionHandler->GetCapturedMessage();
		TestTrue(
			*FString::Printf(TEXT("Exception contains '%s' (got '%s')"), *Fragment, *Exception),
			Exception.Contains(Fragment));
		ResetHandler();
	}

	// Clears the workspace-root override so no project resolves, then asserts InvokeTool raises the
	// "no project is active" error. Skips (AddInfo) when a real Verse Project is open in this
	// session, since the no-active-project path is not then exercisable.
	void ExpectNoActiveProjectError(TFunction<void()>&& InvokeTool)
	{
		VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceRootOverrideForTesting(FString());
		if (VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().GetProjectInfo().bIsActive)
		{
			AddInfo(TEXT("A Verse Project is open; the no-active-project path is not exercisable here."));
			return;
		}
		ExceptionHandler->CallWithinScriptContext(MoveTemp(InvokeTool));
		ExpectExceptionContains(TEXT("no project is active"));
	}

	// Absolute path of Leaf placed in Root's PARENT directory -- i.e. OUTSIDE the workspace root, but still
	// inside the transient automation tree. Used as a target the tools must refuse to reach.
	FString OutsideRootAbsolutePath(const FString& Leaf) const
	{
		return FPaths::Combine(FPaths::GetPath(Root), Leaf);
	}

	// Create a sentinel .verse file OUTSIDE the workspace root and return its absolute path.
	FString CreateOutsideSentinel(const FString& Leaf, const FString& Content)
	{
		const FString Absolute = OutsideRootAbsolutePath(Leaf);
		FFileHelper::SaveStringToFile(Content, *Absolute, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		return Absolute;
	}

	bool AbsoluteFileExists(const FString& AbsolutePath) const
	{
		return IFileManager::Get().FileExists(*AbsolutePath);
	}

	FString ReadAbsoluteFile(const FString& AbsolutePath) const
	{
		FString Out;
		FFileHelper::LoadFileToString(Out, *AbsolutePath);
		return Out;
	}

	void DeleteAbsolute(const FString& AbsolutePath)
	{
		IFileManager::Get().Delete(*AbsolutePath, /*RequireExists=*/ false, /*EvenReadOnly=*/ true, /*Quiet=*/ true);
	}

	// A directory junction needs no privilege on NTFS, unlike a symlink; cmd gets backslash paths. OutFailure
	// says why when the junction could not be made.
	bool CreateJunction(const FString& LinkAbsolute, const FString& TargetAbsolute, FString& OutFailure)
	{
#if PLATFORM_WINDOWS
		FString LinkPlatform = FPaths::ConvertRelativePathToFull(LinkAbsolute);
		FPaths::MakePlatformFilename(LinkPlatform);
		FString TargetPlatform = FPaths::ConvertRelativePathToFull(TargetAbsolute);
		FPaths::MakePlatformFilename(TargetPlatform);
		int32 ReturnCode = 0;
		FString StandardOutput;
		FString StandardError;
		const FString Arguments = FString::Printf(TEXT("/c mklink /J \"%s\" \"%s\""), *LinkPlatform, *TargetPlatform);
		if (!FPlatformProcess::ExecProcess(TEXT("cmd.exe"), *Arguments, &ReturnCode, &StandardOutput, &StandardError))
		{
			OutFailure = TEXT("cmd.exe could not be launched");
			return false;
		}
		if (ReturnCode != 0)
		{
			OutFailure = FString::Printf(TEXT("mklink exited with %d: %s"), ReturnCode, *StandardError.TrimStartAndEnd());
			return false;
		}
		return true;
#else
		OutFailure = TEXT("directory junctions exist on Windows only");
		return false;
#endif
	}

	void RemoveJunction(const FString& LinkAbsolute)
	{
		IFileManager::Get().DeleteDirectory(*LinkAbsolute, /*RequireExists=*/ false, /*Tree=*/ false);
	}

	// Creates a throwaway directory outside the workspace root holding "outside.verse", and a junction to it at
	// Root/LinkRelativePath. When the junction cannot be made the case is reported as not exercisable, the
	// directory is removed and false is returned.
	bool PlantJunctionToOutsideDirectory(const FString& LinkRelativePath, FString& OutLink, FString& OutTargetDir)
	{
		OutTargetDir = OutsideRootAbsolutePath(TEXT("JunctionTarget_") + FGuid::NewGuid().ToString());
		IFileManager::Get().MakeDirectory(*OutTargetDir, /*Tree=*/ true);
		FFileHelper::SaveStringToFile(FString(TEXT("outside\n")), *FPaths::Combine(OutTargetDir, TEXT("outside.verse")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);

		OutLink = FPaths::Combine(Root, LinkRelativePath);
		FString Failure;
		if (!CreateJunction(OutLink, OutTargetDir, Failure))
		{
			AddInfo(FString::Printf(TEXT("Could not create a directory junction here (%s); the junction case is not exercisable."), *Failure));
			IFileManager::Get().DeleteDirectory(*OutTargetDir, /*RequireExists=*/ false, /*Tree=*/ true);
			return false;
		}
		return true;
	}

	// The junction is removed BEFORE its target and before AfterEach: TeardownFixture's recursive delete of Root
	// follows junctions and would otherwise delete the target's content.
	void RemoveJunctionAndTarget(const FString& Link, const FString& TargetDir)
	{
		RemoveJunction(Link);
		IFileManager::Get().DeleteDirectory(*TargetDir, /*RequireExists=*/ false, /*Tree=*/ true);
	}

	// Plants a junction inside the all-Verse fixture directory "verseonly" pointing at a directory outside the
	// workspace root, runs InvokeTool and asserts the tool refused and left the junction target intact.
	void ExpectJunctionInsideSubtreeIsRefused(TFunction<void()>&& InvokeTool, const FString& DestinationRelativePath = FString())
	{
		FString Link;
		FString TargetDir;
		if (!PlantJunctionToOutsideDirectory(TEXT("verseonly/linked"), Link, TargetDir))
		{
			return;
		}
		const FString TargetFile = FPaths::Combine(TargetDir, TEXT("outside.verse"));

		ExceptionHandler->CallWithinScriptContext(MoveTemp(InvokeTool));
		ExpectExceptionContains(TEXT("non-Verse files or links"));
		TestTrue(TEXT("Junction target untouched"), AbsoluteFileExists(TargetFile));
		TestEqual(TEXT("Junction target content untouched"), ReadAbsoluteFile(TargetFile), FString(TEXT("outside\n")));
		TestTrue(TEXT("Source still on disk"), FixtureFileExists(TEXT("verseonly/d.verse")));
		if (!DestinationRelativePath.IsEmpty())
		{
			TestFalse(TEXT("Destination not created"), FixtureDirExists(DestinationRelativePath));
		}

		RemoveJunctionAndTarget(Link, TargetDir);
	}

	// Workspace read-access fixtures. Injected entirely through the test-only workspace folders override, so
	// these tests do NOT depend on a real Verse build having published the workspace: LinkedDir holds the
	// external packages the workspace links to (engine-source-like).
	FString LinkedDir;

	void SetupGeneratedProject()
	{
		LinkedDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(
			FPaths::AutomationTransientDir(), TEXT("VerseSourceEditorSubsystemLinked"), FGuid::NewGuid().ToString()));
		FPaths::NormalizeDirectoryName(LinkedDir);

		// Packages the workspace links to. The module names a folder "<VRI> (<PublicName|Name>)", matching the
		// Verse Explorer; the parenthesized name is what keeps packages sharing a VRI distinct.
		//  - A "/Example.com"                     -> folder "/Example.com (Example.com)"
		//  - B "/UnrealEngine.com/Assets" (VRI has a '/') -> "/UnrealEngine.com/Assets (UnrealEngine.com-Assets)"
		//  - C dirPath == the project Content root -> EXCLUDED (already mapped under the Verse root "")
		//  - D1/D2 both "/Shared.com" -> "/Shared.com (Shared.com)" and "/Shared.com (Shared.com-Assets)"
		const FString PackageADir = FPaths::Combine(LinkedDir, TEXT("pkgA"));
		const FString PackageBDir = FPaths::Combine(LinkedDir, TEXT("pkgB"));
		const FString PackageD1Dir = FPaths::Combine(LinkedDir, TEXT("pkgD1"));
		const FString PackageD2Dir = FPaths::Combine(LinkedDir, TEXT("pkgD2"));
		auto WriteLinkedFile = [](const FString& AbsolutePath, const TCHAR* Content)
		{
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(AbsolutePath), /*Tree=*/ true);
			FFileHelper::SaveStringToFile(FString(Content), *AbsolutePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		};
		WriteLinkedFile(FPaths::Combine(PackageADir, TEXT("Api/Thing.verse")), TEXT("linked_marker_TOKEN\n"));
		WriteLinkedFile(FPaths::Combine(PackageBDir, TEXT("Sub/Widget.verse")), TEXT("slashed_marker_TOKEN\n"));
		WriteLinkedFile(FPaths::Combine(PackageD1Dir, TEXT("M/One.verse")), TEXT("shared_one_TOKEN\n"));
		WriteLinkedFile(FPaths::Combine(PackageD2Dir, TEXT("M/Two.verse")), TEXT("shared_two_TOKEN\n"));

		TArray<FVerseWorkspaceFolder> Folders;
		Folders.Add({ TEXT("/Example.com (Example.com)"), PackageADir, TEXT("/Example.com"), /*bIsReadOnly=*/ true });
		Folders.Add({ TEXT("/UnrealEngine.com/Assets (UnrealEngine.com-Assets)"), PackageBDir, TEXT("/UnrealEngine.com/Assets"), /*bIsReadOnly=*/ true });
		Folders.Add({ TEXT("/projTest (projTest)"), Root, TEXT("/projTest"), /*bIsReadOnly=*/ false });
		Folders.Add({ TEXT("/Shared.com (Shared.com)"), PackageD1Dir, TEXT("/Shared.com"), /*bIsReadOnly=*/ true });
		Folders.Add({ TEXT("/Shared.com (Shared.com-Assets)"), PackageD2Dir, TEXT("/Shared.com"), /*bIsReadOnly=*/ true });
		VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceFoldersOverrideForTesting(MoveTemp(Folders));
	}

	void TeardownGeneratedProject()
	{
		// Back to the outer fixture's state: no mounts at all, not the live project's folders.
		VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceFoldersOverrideForTesting(TArray<FVerseWorkspaceFolder>());
		if (!LinkedDir.IsEmpty())
		{
			IFileManager::Get().DeleteDirectory(*LinkedDir, /*RequireExists=*/ false, /*Tree=*/ true);
		}
		LinkedDir.Reset();
	}

END_DEFINE_SPEC(FVerseSourceEditorSubsystemFileToolsSpec)

void FVerseSourceEditorSubsystemFileToolsSpec::Define()
{
	BeforeEach([this]
	{
		SetupFixture();
		ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
	});

	AfterEach([this]
	{
		ExpectNoException();
		TeardownFixture();
	});

	Describe(TEXT("project and workspace"), [this]
	{
		It(TEXT("GetProjectInfo reports the overridden root as the active project"), [this]
		{
			const FVerseSourceEditorProjectInfo Info = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().GetProjectInfo();
			TestTrue(TEXT("Active"), Info.bIsActive);
			TestEqual(TEXT("Content directory is the fixture root"), Info.ContentDirectory, Root);
			TestEqual(TEXT("Root path is the own package mount"), Info.RootPath, VerseSourceEditorSubsystemFileTests::TestMountRootBare());
		});

		It(TEXT("GetWorkspaceFolders lists the own package first and addresses a slash-less grouping folder by a leading '/'"), [this]
		{
			// UEFN groups the built-in digests under one folder named "Built-in Digests", with no leading '/' and no Verse path.
			const FString DigestsDir = OutsideRootAbsolutePath(TEXT("digests_") + FGuid::NewGuid().ToString());
			IFileManager::Get().MakeDirectory(*DigestsDir, /*Tree=*/ true);
			FFileHelper::SaveStringToFile(FString(TEXT("digest_TOKEN\n")), *FPaths::Combine(DigestsDir, TEXT("Fortnite.digest.verse")));

			TArray<FVerseWorkspaceFolder> Folders;
			Folders.Add({ TEXT("/projTest (projTest)"), Root, TEXT("/projTest"), /*bIsReadOnly=*/ false });
			Folders.Add({ TEXT("/projTest/Assets (projTest-Assets)"), FPaths::Combine(Root, TEXT("sub")), TEXT("/projTest/Assets"), /*bIsReadOnly=*/ true });
			Folders.Add({ TEXT("Built-in Digests"), DigestsDir, FString(), /*bIsReadOnly=*/ false });
			VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceFoldersOverrideForTesting(MoveTemp(Folders));

			const TArray<FVerseWorkspaceFolderInfo> Mounts = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().GetWorkspaceFolders();
			if (TestEqual(TEXT("Own package plus the digests folder; the folder under the content root is not a mount"), Mounts.Num(), 2))
			{
				TestEqual(TEXT("Own package first"), Mounts[0].Path, VerseSourceEditorSubsystemFileTests::TestMountRootBare());
				TestEqual(TEXT("Own package Verse path comes from its folder"), Mounts[0].VersePath, FString(TEXT("/projTest")));
				TestFalse(TEXT("Own package is editable"), Mounts[0].bIsReadOnly);
				TestEqual(TEXT("Grouping folder gains a leading '/'"), Mounts[1].Path, FString(TEXT("/Built-in Digests")));
				TestTrue(TEXT("Grouping folder is read-only"), Mounts[1].bIsReadOnly);
			}

			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries]
			{
				Entries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT(""), /*bRecursive=*/ false);
			});
			ExpectNoException();
			TestTrue(TEXT("Root listing shows the grouping folder under its mount path"),
				Entries.ContainsByPredicate([](const FVerseFileEntry& Entry) { return Entry.Name == TEXT("/Built-in Digests") && Entry.Type == EVerseFileEntryType::Directory; }));

			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(TEXT("/Built-in Digests/Fortnite.digest.verse"), {});
			});
			ExpectNoException();
			TestEqual(TEXT("A digest resolves through the grouping folder"), Content, FString(TEXT("digest_TOKEN")));

			VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceFoldersOverrideForTesting(TArray<FVerseWorkspaceFolder>());
			IFileManager::Get().DeleteDirectory(*DigestsDir, /*RequireExists=*/ false, /*Tree=*/ true);
		});
	});

	Describe(TEXT("workspace read access"), [this]
	{
		BeforeEach([this] { SetupGeneratedProject(); });
		AfterEach([this] { TeardownGeneratedProject(); });

		It(TEXT("ReadFile follows a workspace folder ('<VRI> (<Name>)') to a dir outside the project (R2)"), [this]
		{
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				// Folder names match the Verse Explorer exactly: "<VRI> (<Name>)".
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(TEXT("/Example.com (Example.com)/Api/Thing.verse"), {});
			});
			ExpectNoException();
			TestTrue(TEXT("Linked file content read"), Content.Contains(TEXT("linked_marker_TOKEN")));
		});

		It(TEXT("ReadFile follows a link folder whose VRI contains a slash"), [this]
		{
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				// The folder "/UnrealEngine.com/Assets (UnrealEngine.com-Assets)" has internal '/'s (from the VRI)
				// plus a parenthesized name; it is matched opaquely, not split. "Sub/Widget.verse" is within it.
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(TEXT("/UnrealEngine.com/Assets (UnrealEngine.com-Assets)/Sub/Widget.verse"), {});
			});
			ExpectNoException();
			TestTrue(TEXT("Slashed-VRI linked file content read"), Content.Contains(TEXT("slashed_marker_TOKEN")));
		});

		It(TEXT("ReadFile follows a link folder for a package that shares a VRI (distinguished by name)"), [this]
		{
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				// Two packages share "/Shared.com"; their names keep the folders distinct.
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(TEXT("/Shared.com (Shared.com-Assets)/M/Two.verse"), {});
			});
			ExpectNoException();
			TestTrue(TEXT("Shared-VRI link file content read"), Content.Contains(TEXT("shared_two_TOKEN")));
		});

		It(TEXT("Content keeps precedence and is unaffected by the fallback"), [this]
		{
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(TEXT("/VerseSourceEditorSubsystemTest/a.verse"), {});
			});
			ExpectNoException();
			TestTrue(TEXT("Content file still read from Content"), Content.Contains(TEXT("hello world")));
		});

		It(TEXT("ListFiles(\"\", recursive) lists a mount per package (own package + '<VRI> (<Name>)' links) and recurses into each"), [this]
		{
			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries]
			{
				Entries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT(""), /*bRecursive=*/ true);
			});
			ExpectNoException();

			bool bHasPlain = false;               // "/Example.com (Example.com)"
			bool bHasSlashedVri = false;          // VRI with a '/' -> "/UnrealEngine.com/Assets (UnrealEngine.com-Assets)"
			bool bSplitSlashedVri = false;        // must NOT be split into "/UnrealEngine.com"
			bool bHasSharedA = false;             // shared VRI, distinct by name -> "/Shared.com (Shared.com)"
			bool bHasSharedB = false;             // shared VRI, distinct by name -> "/Shared.com (Shared.com-Assets)"
			bool bHasOwnPackageMount = false;     // the project's own Content, mounted at its real package path
			bool bHasDuplicateContentLink = false;// the workspace's content-root folder must NOT also appear as a link folder
			bool bRecursedIntoLink = false;       // root-recursive listing descends into link folders
			for (const FVerseFileEntry& Entry : Entries)
			{
				const bool bDir = Entry.Type == EVerseFileEntryType::Directory;
				if (Entry.Name == TEXT("/Example.com (Example.com)") && bDir)
				{
					bHasPlain = true;
				}
				if (Entry.Name == TEXT("/UnrealEngine.com/Assets (UnrealEngine.com-Assets)") && bDir)
				{
					bHasSlashedVri = true;
				}
				if (Entry.Name == TEXT("/UnrealEngine.com") || Entry.Name == TEXT("/UnrealEngine.com/Assets"))
				{
					bSplitSlashedVri = true;
				}
				if (Entry.Name == TEXT("/Shared.com (Shared.com)") && bDir)
				{
					bHasSharedA = true;
				}
				if (Entry.Name == TEXT("/Shared.com (Shared.com-Assets)") && bDir)
				{
					bHasSharedB = true;
				}
				if (Entry.Name == VerseSourceEditorSubsystemFileTests::TestMountRootBare() && bDir)
				{
					bHasOwnPackageMount = true;
				}
				if (Entry.Name.StartsWith(TEXT("/projTest")))
				{
					bHasDuplicateContentLink = true;
				}
				if (Entry.Name == TEXT("/Example.com (Example.com)/Api/Thing.verse"))
				{
					bRecursedIntoLink = true;
				}
			}
			TestTrue(TEXT("Folder named '<VRI> (<Name>)'"), bHasPlain);
			TestTrue(TEXT("Slashed VRI kept whole in '<VRI> (<Name>)'"), bHasSlashedVri);
			TestFalse(TEXT("Slashed VRI not split at its internal slash"), bSplitSlashedVri);
			TestTrue(TEXT("Shared VRI: package A folder present"), bHasSharedA);
			TestTrue(TEXT("Shared VRI: package B folder present"), bHasSharedB);
			TestTrue(TEXT("Project's own package listed as a top-level mount"), bHasOwnPackageMount);
			TestFalse(TEXT("Content root is not duplicated as a link folder"), bHasDuplicateContentLink);
			TestTrue(TEXT("Root-recursive listing descends into link folders"), bRecursedIntoLink);
		});

		It(TEXT("ListFiles targeting a link folder recurses into it"), [this]
		{
			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries]
			{
				Entries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT("/Example.com (Example.com)"), /*bRecursive=*/ true);
			});
			ExpectNoException();
			bool bFoundNestedFile = false;
			bool bFoundNestedDir = false;
			for (const FVerseFileEntry& Entry : Entries)
			{
				if (Entry.Name == TEXT("/Example.com (Example.com)/Api") && Entry.Type == EVerseFileEntryType::Directory)
				{
					bFoundNestedDir = true;
				}
				if (Entry.Name == TEXT("/Example.com (Example.com)/Api/Thing.verse") && Entry.Type == EVerseFileEntryType::File)
				{
					bFoundNestedFile = true;
				}
			}
			TestTrue(TEXT("Nested dir listed when the link folder is targeted"), bFoundNestedDir);
			TestTrue(TEXT("Nested file listed when the link folder is targeted"), bFoundNestedFile);
		});

		It(TEXT("FileTree(\"\") keeps a slashed-VRI package label whole and joins its only entry to it"), [this]
		{
			FString Tree;
			ExceptionHandler->CallWithinScriptContext([&Tree]
			{
				Tree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(TEXT(""), {});
			});
			ExpectNoException();
			TestTrue(TEXT("Slashed-VRI package labeled whole, sharing its line with its only entry"), Tree.Contains(TEXT("\n/UnrealEngine.com/Assets (UnrealEngine.com-Assets)/Sub/Widget.verse\n")));
			TestFalse(TEXT("No entry is labeled by a full nested path"), Tree.Contains(TEXT("\u2500\u2500 /UnrealEngine.com/Assets (UnrealEngine.com-Assets)/Sub")));
		});

		It(TEXT("FileTree(\"\") keeps a package whose VRI extends the own package's path at the top level"), [this]
		{
			const FString PackageDir = FPaths::Combine(LinkedDir, TEXT("pkgNested"));
			IFileManager::Get().MakeDirectory(*FPaths::Combine(PackageDir, TEXT("Api")), /*Tree=*/ true);
			FFileHelper::SaveStringToFile(FString(TEXT("nested\n")), *FPaths::Combine(PackageDir, TEXT("Api/Lib.verse")));

			const FString LibVersePath = VerseSourceEditorSubsystemFileTests::TestMountRootBare() + TEXT("/Lib");
			TArray<FVerseWorkspaceFolder> Folders;
			Folders.Add({ LibVersePath + TEXT(" (Lib)"), PackageDir, LibVersePath, /*bIsReadOnly=*/ true });
			VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SetWorkspaceFoldersOverrideForTesting(MoveTemp(Folders));

			FString Tree;
			ExceptionHandler->CallWithinScriptContext([&Tree]
			{
				Tree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(TEXT(""), {});
			});
			ExpectNoException();
			TestTrue(TEXT("Linked package is a top-level entry labeled by its full path"), Tree.Contains(TEXT("\n") + VerseSourceEditorSubsystemFileTests::TestMountRootBare() + TEXT("/Lib (Lib)/Api/Lib.verse\n")));
			TestFalse(TEXT("Linked package is not nested under the own package"), Tree.Contains(TEXT("\u2500\u2500 Lib (Lib)/")));

			FString ShallowTree;
			ExceptionHandler->CallWithinScriptContext([&ShallowTree]
			{
				ShallowTree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(TEXT(""), 2);
			});
			ExpectNoException();
			TestTrue(TEXT("Directory at the limit inside the linked package is rendered"), ShallowTree.Contains(TEXT("\n") + VerseSourceEditorSubsystemFileTests::TestMountRootBare() + TEXT("/Lib (Lib)/Api/\n")));

			// The label the listing hands out must round-trip: it is also a Content-shaped path (the mount key
			// extends the own package's mount), which R1 translates to a Content location that does not exist.
			const FString NestedMountPath = VerseSourceEditorSubsystemFileTests::TestMountRootBare() + TEXT("/Lib (Lib)");
			const FString NestedFilePath = NestedMountPath + TEXT("/Api/Lib.verse");
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content, &NestedFilePath]
			{
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(NestedFilePath, {});
			});
			ExpectNoException();
			TestEqual(TEXT("The listed nested-package path reads back"), Content, FString(TEXT("nested")));

			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries, &NestedMountPath]
			{
				Entries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(NestedMountPath, /*bRecursive=*/ true);
			});
			ExpectNoException();
			TestTrue(TEXT("Listing the nested package itself finds its file"), Entries.ContainsByPredicate([&NestedFilePath](const FVerseFileEntry& Entry)
			{
				return Entry.Name == NestedFilePath && Entry.Type == EVerseFileEntryType::File;
			}));

			// The own package's "sub/c.verse" also contains the token, so the match is looked up, not counted.
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("nested"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), {});
			});
			ExpectNoException();
			const FVerseSearchMatch* NestedMatch = Matches.FindByPredicate([&NestedFilePath](const FVerseSearchMatch& Match)
			{
				return Match.FilePath == NestedFilePath;
			});
			if (TestNotNull(TEXT("SearchFiles reports the nested package's file under its listed path"), NestedMatch))
			{
				FString MatchContent;
				ExceptionHandler->CallWithinScriptContext([&MatchContent, NestedMatch]
				{
					MatchContent = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(NestedMatch->FilePath, {});
				});
				ExpectNoException();
				TestEqual(TEXT("The SearchFiles path reads back"), MatchContent, FString(TEXT("nested")));
			}

			ExceptionHandler->CallWithinScriptContext([&NestedMountPath]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(NestedMountPath + TEXT("/Api/Missing.verse"), {});
			});
			ExpectExceptionContains(TEXT("file does not exist"));
		});

		It(TEXT("a missing leaf under a linked package reports a missing file or directory"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(TEXT("/Example.com (Example.com)/Api/Missing.verse"), {});
			});
			ExpectExceptionContains(TEXT("file does not exist"));

			ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT("/Example.com (Example.com)/Missing"), /*bRecursive=*/ false);
			});
			ExpectExceptionContains(TEXT("directory does not exist"));
		});

		It(TEXT("SearchFiles searches linked packages too, and PathGlob scopes it back to one mount"), [this]
		{
			// One virtual filesystem: a full SearchFiles reaches into the linked packages (the token lives only in a
			// link), and a PathGlob scoped to the own package excludes them.
			TArray<FVerseSearchMatch> AllMatches;
			ExceptionHandler->CallWithinScriptContext([&AllMatches]
			{
				AllMatches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("linked_marker_TOKEN"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), {});
			});
			ExpectNoException();
			TestTrue(TEXT("Full SearchFiles finds the token inside the linked package"), AllMatches.Num() > 0);

			TArray<FVerseSearchMatch> ScopedMatches;
			ExceptionHandler->CallWithinScriptContext([&ScopedMatches]
			{
				// Scope to the project's own package mount; the token is not there.
				ScopedMatches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("linked_marker_TOKEN"), /*bRegex=*/false, /*bCaseSensitive=*/false, VerseSourceEditorSubsystemFileTests::TestMountRootBare() + TEXT("/**"), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Own-package-scoped SearchFiles excludes the link"), ScopedMatches.Num(), 0);
		});

		It(TEXT("editing tools refuse a .vproject path and a link path"), [this]
		{
			// A .vproject under Content is not editable (edit surface stays .verse-only).
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(TEXT("/VerseSourceEditorSubsystemTest/new.vproject"), TEXT("x"), {}, /*bCreateIfMissing=*/ true);
			});
			ExpectExceptionContains(TEXT("not a Verse source file"));
			TestFalse(TEXT("No .vproject created under Content"), FixtureFileExists(TEXT("new.vproject")));

			// A link path is outside Content, so an edit tool cannot reach it.
			ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(TEXT("/Shared.com (Shared.com)/M/One.verse"), TEXT("x"), {}, /*bCreateIfMissing=*/ true);
			});
			ExpectExceptionContains(TEXT("mounted Verse content root"));
		});
	});

	Describe(TEXT("SearchFiles"), [this]
	{
		It(TEXT("finds literal matches only in .verse files"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("hello"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), {});
			});
			ExpectNoException();

			// "hello" (case-insensitive) is in a.verse and b.verse; notes.txt must not be searched.
			TestEqual(TEXT("Two matches"), Matches.Num(), 2);
			for (const FVerseSearchMatch& Match : Matches)
			{
				TestTrue(
					*FString::Printf(TEXT("Match is in a .verse file: %s"), *Match.FilePath),
					Match.FilePath.EndsWith(TEXT(".verse")));
			}
		});

		It(TEXT("a regex is matched case-sensitively"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				// Case-sensitive: "hello" matches a.verse's "hello", not b.verse's "HELLO".
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("hello"), /*bRegex=*/true, /*bCaseSensitive=*/true, TEXT(""), {});
			});
			ExpectNoException();

			// Only a.verse has lower-case "hello"; b.verse's "HELLO" does not match.
			TestEqual(TEXT("One case-sensitive match"), Matches.Num(), 1);
			if (Matches.Num() == 1)
			{
				TestTrue(TEXT("Match in a.verse"), Matches[0].FilePath.EndsWith(TEXT("a.verse")));
				TestEqual(TEXT("Match on line 1"), Matches[0].Span.StartLine, 1);
				TestEqual(TEXT("Match at column 0"), Matches[0].Span.StartCharacter, 0);
				TestEqual(TEXT("Match line text"), Matches[0].LineText, FString(TEXT("hello world")));
			}
		});

		It(TEXT("supports regex matching (case-sensitive)"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				// Case-sensitive: "h.llo" matches a.verse's "hello", not b.verse's "HELLO".
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("h.llo"), /*bRegex=*/true, /*bCaseSensitive=*/true, TEXT(""), {});
			});
			ExpectNoException();
			TestEqual(TEXT("One regex match"), Matches.Num(), 1);
		});

		It(TEXT("a regex honors an inline (?i) flag for case-insensitivity"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				// (?i) makes the regex case-insensitive: matches both "hello" and "HELLO".
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("(?i)h.llo"), /*bRegex=*/true, /*bCaseSensitive=*/true, TEXT(""), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Two case-insensitive regex matches"), Matches.Num(), 2);
		});

		It(TEXT("a regex ignores case when bCaseSensitive is unset"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("h.llo"), /*bRegex=*/true, /*bCaseSensitive=*/false, TEXT(""), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Matches both 'hello' and 'HELLO'"), Matches.Num(), 2);
		});

		It(TEXT("a literal search honors bCaseSensitive"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("hello"), /*bRegex=*/false, /*bCaseSensitive=*/true, TEXT(""), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Only a.verse's lower-case 'hello'"), Matches.Num(), 1);
		});

		It(TEXT("a regex alternation matches every branch"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("hello|beta"), /*bRegex=*/true, /*bCaseSensitive=*/true, TEXT(""), {});
			});
			ExpectNoException();
			TestEqual(TEXT("a.verse's 'hello' and b.verse's 'beta'"), Matches.Num(), 2);
		});

		It(TEXT("a literal search does not interpret regex metacharacters"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("hello|beta"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), {});
			});
			ExpectNoException();
			TestEqual(TEXT("No line contains the pipe literally"), Matches.Num(), 0);
		});

		It(TEXT("a literal search matches a slash-delimited Verse path exactly"), [this]
		{
			// Verse paths are slash-delimited and full of '.', so they only survive a literal search: as a
			// regex the '.' would also match the 'X' on the second line.
			WriteFixtureFile(
				TEXT("paths.verse"),
				TEXT("using { /Fortnite.com/Devices/ }\nusing { /FortniteXcom/Devices/ }\n"));
			const FString PathGlob = VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("paths.verse"));

			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches, &PathGlob]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(
					TEXT("/Fortnite.com/Devices/"), /*bRegex=*/false, /*bCaseSensitive=*/false, PathGlob, {});
			});
			ExpectNoException();
			TestEqual(TEXT("Only the exact path"), Matches.Num(), 1);

			ExceptionHandler->CallWithinScriptContext([&Matches, &PathGlob]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(
					TEXT("/Fortnite.com/Devices/"), /*bRegex=*/true, /*bCaseSensitive=*/false, PathGlob, {});
			});
			ExpectNoException();
			TestEqual(TEXT("As a regex the '.' matches both lines"), Matches.Num(), 2);
		});

		It(TEXT("honors MaxResults"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("hello"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), 1);
			});
			ExpectNoException();
			TestEqual(TEXT("Capped at one match"), Matches.Num(), 1);
		});

		It(TEXT("restricts the search with a glob"), [this]
		{
			// PathGlob filters against the full virtual path; "**/a.verse" scopes the search to that file.
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("hello"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT("**/a.verse"), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Only a.verse searched"), Matches.Num(), 1);
		});

		It(TEXT("restricts the search with a glob of several '**' segments"), [this]
		{
			// The matcher memoizes the (glob, path) states it has already rejected, so that stacked '**'
			// segments cost one visit each instead of re-exploring what an earlier one ruled out. That must not
			// change the answer: '**' matches zero segments as well as many, so eight of them still resolve to
			// the one file whose leaf matches, and to nothing when no leaf does.
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("ve"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT("**/**/**/**/**/**/**/**/e.verse"), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Only verseonly/deep/e.verse searched"), Matches.Num(), 1);

			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("ve"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT("**/**/**/**/no-such-leaf.verse"), {});
			});
			ExpectNoException();
			TestEqual(TEXT("No file matches the stacked glob"), Matches.Num(), 0);
		});

		It(TEXT("returns no matches when nothing matches"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("no-such-token-xyz"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Empty result"), Matches.Num(), 0);
		});

		It(TEXT("raises when Pattern is empty"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT(""), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), {});
			});
			ExpectExceptionContains(TEXT("Pattern must not be empty"));
		});

		It(TEXT("raises when MaxResults is below one"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("hello"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), 0);
			});
			ExpectExceptionContains(TEXT("MaxResults must be >= 1"));
		});

		It(TEXT("raises when Pattern contains a line break"), [this]
		{
			// Both flavours of terminator, and both matching modes: the matcher is per-line either way, so
			// neither could ever match rather than quietly returning nothing.
			for (const TCHAR* Pattern : { TEXT("hello\nworld"), TEXT("hello\rworld") })
			{
				for (const bool bRegex : { false, true })
				{
					ExceptionHandler->CallWithinScriptContext([Pattern, bRegex]
					{
						VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(Pattern, bRegex, /*bCaseSensitive=*/false, TEXT(""), {});
					});
					ExpectExceptionContains(TEXT("must not contain a line break"));
				}
			}
		});

		It(TEXT("raises when a regex Pattern is ill-formed"), [this]
		{
			// An expression ICU cannot compile yields a pattern that never matches, which would otherwise read
			// as "no matches found".
			for (const TCHAR* Pattern : { TEXT("("), TEXT("[a-"), TEXT("*") })
			{
				ExceptionHandler->CallWithinScriptContext([Pattern]
				{
					VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(Pattern, /*bRegex=*/true, /*bCaseSensitive=*/false, TEXT(""), {});
				});
				ExpectExceptionContains(TEXT("is not a valid regular expression"));
			}
		});

		It(TEXT("a literal search accepts text that is not a valid regex"), [this]
		{
			// The compile guard is regex-only: as a literal, an unbalanced '(' is just text to search for.
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("("), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), {});
			});
			ExpectNoException();
			TestEqual(TEXT("No fixture line contains a parenthesis"), Matches.Num(), 0);
		});

		It(TEXT("raises for a regex that matches no characters"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				// "z*" matches the empty string on every line of a.verse, which contains no 'z'.
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("z*"), /*bRegex=*/true, /*bCaseSensitive=*/false, VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), {});
			});
			ExpectExceptionContains(TEXT("matched no characters"));
			TestEqual(TEXT("No spans returned"), Matches.Num(), 0);
		});

		It(TEXT("raises for a zero-width lookahead match"), [this]
		{
			// A lookahead consumes nothing, so it passes an "expression can match empty" pre-check but
			// still yields an empty span; the check has to sit on the resolved match.
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("(?=hello)"), /*bRegex=*/true, /*bCaseSensitive=*/false, VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), {});
			});
			ExpectExceptionContains(TEXT("matched no characters"));
			TestEqual(TEXT("No spans returned"), Matches.Num(), 0);
		});

		It(TEXT("reports the matched substring span"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("world"), /*bRegex=*/false, /*bCaseSensitive=*/false, VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), {});
			});
			ExpectNoException();
			TestEqual(TEXT("One match"), Matches.Num(), 1);
			if (Matches.Num() == 1)
			{
				// a.verse line index 1 is "hello world"; "world" spans [6, 11) (0-indexed, end-exclusive).
				TestEqual(TEXT("Start line"), Matches[0].Span.StartLine, 1);
				TestEqual(TEXT("End line equals start line"), Matches[0].Span.EndLine, 1);
				TestEqual(TEXT("Start character"), Matches[0].Span.StartCharacter, 6);
				TestEqual(TEXT("End character"), Matches[0].Span.EndCharacter, 11);
			}
		});

		It(TEXT("returns no matches for an empty file"), [this]
		{
			WriteFixtureFile(TEXT("empty.verse"), TEXT(""));
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("x"), /*bRegex=*/false, /*bCaseSensitive=*/false, VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("empty.verse")), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Empty file yields no matches"), Matches.Num(), 0);
		});

		It(TEXT("matches the final line of a newline-terminated file with no spurious trailing line"), [this]
		{
			// a.verse = "alpha\nhello world\ngamma\n"; "gamma" is the last content line (index 2).
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("gamma"), /*bRegex=*/false, /*bCaseSensitive=*/false, VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), {});
			});
			ExpectNoException();
			TestEqual(TEXT("One match"), Matches.Num(), 1);
			if (Matches.Num() == 1)
			{
				TestEqual(TEXT("On line index 2"), Matches[0].Span.StartLine, 2);
			}
		});
	});

	Describe(TEXT("ListFiles"), [this]
	{
		It(TEXT("lists the own package as a mount at the root, then its .verse files and directories when descended"), [this]
		{
			// The root ("") lists mounts, not the Content root's files directly: the own package is one
			// top-level directory entry (no links configured in this fixture).
			TArray<FVerseFileEntry> RootEntries;
			ExceptionHandler->CallWithinScriptContext([&RootEntries]
			{
				RootEntries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT(""), false);
			});
			ExpectNoException();

			bool bHasOwnPackageMount = false;
			for (const FVerseFileEntry& Entry : RootEntries)
			{
				if (Entry.Name == VerseSourceEditorSubsystemFileTests::TestMountRootBare() && Entry.Type == EVerseFileEntryType::Directory)
				{
					bHasOwnPackageMount = true;
				}
			}
			TestTrue(TEXT("Own package listed as a top-level mount"), bHasOwnPackageMount);

			// Descend into the mount to see its files; other (non-.verse) files are omitted there.
			TArray<FVerseFileEntry> PackageEntries;
			ExceptionHandler->CallWithinScriptContext([&PackageEntries]
			{
				PackageEntries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(VerseSourceEditorSubsystemFileTests::TestMountRootBare(), false);
			});
			ExpectNoException();

			TArray<FString> Names;
			for (const FVerseFileEntry& Entry : PackageEntries)
			{
				Names.Add(Entry.Name);
			}
			TestTrue(TEXT("a.verse listed"), Names.Contains(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse"))));
			TestTrue(TEXT("b.verse listed"), Names.Contains(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("b.verse"))));
			TestTrue(TEXT("sub dir listed"), Names.Contains(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("sub"))));
			TestFalse(TEXT("notes.txt omitted"), Names.Contains(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("notes.txt"))));
		});

		It(TEXT("omits non-.verse files inside a subdirectory"), [this]
		{
			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries]
			{
				Entries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("mixed")), false);
			});
			ExpectNoException();
			TestEqual(TEXT("Only f.verse listed"), Entries.Num(), 1);
			if (Entries.Num() == 1)
			{
				TestEqual(TEXT("Entry is mixed/f.verse"), Entries[0].Name, VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("mixed/f.verse")));
				TestTrue(TEXT("Entry is a file"), Entries[0].Type == EVerseFileEntryType::File);
			}
		});

		It(TEXT("recurses into subdirectories, naming entries by their full virtual path"), [this]
		{
			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries]
			{
				Entries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT(""), true);
			});
			ExpectNoException();

			TArray<FString> Names;
			for (const FVerseFileEntry& Entry : Entries)
			{
				Names.Add(Entry.Name);
			}
			TestTrue(TEXT("nested sub/c.verse listed"), Names.Contains(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("sub/c.verse"))));
			TestTrue(TEXT("nested verseonly/deep/e.verse listed"), Names.Contains(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly/deep/e.verse"))));
			TestFalse(TEXT("nested mixed/g.txt omitted"), Names.Contains(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("mixed/g.txt"))));
		});

		It(TEXT("reported paths contain no double slash and begin with the mount root"), [this]
		{
			// The mount root carries a trailing '/', so the root-walk join must not emit
			// "/VerseSourceEditorSubsystemTest//a.verse". The own-package mount entry itself is the bare mount root (a package
			// path has no trailing slash); its descendants carry the trailing-slash prefix.
			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries]
			{
				Entries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT(""), true);
			});
			ExpectNoException();
			for (const FVerseFileEntry& Entry : Entries)
			{
				TestTrue(
					*FString::Printf(TEXT("Entry is the mount root or under it: %s"), *Entry.Name),
					Entry.Name == VerseSourceEditorSubsystemFileTests::TestMountRootBare()
						|| Entry.Name.StartsWith(VerseSourceEditorSubsystemFileTests::TestMountRoot));
				TestFalse(
					*FString::Printf(TEXT("Entry has no '//': %s"), *Entry.Name),
					Entry.Name.Contains(TEXT("//")));
			}
		});

		It(TEXT("raises for a missing directory"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("does-not-exist")), false);
			});
			ExpectExceptionContains(TEXT("does not exist"));
		});
	});

	Describe(TEXT("FileTree"), [this]
	{
		It(TEXT("renders a package's .verse files as a tree with counts, omitting directories without Verse"), [this]
		{
			WriteFixtureFile(TEXT("Materials/M_Platform.txt"), TEXT("asset\n"));
			WriteFixtureFile(TEXT("Maps/Island/MainIsland.txt"), TEXT("map\n"));

			FString Tree;
			ExceptionHandler->CallWithinScriptContext([&Tree]
			{
				Tree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(VerseSourceEditorSubsystemFileTests::TestMountRootBare(), {});
			});
			ExpectNoException();

			const FString Expected = FString::Join(TArray<FString>{
				TEXT("a.verse"),
				TEXT("b.verse"),
				TEXT("mixed/f.verse"),
				TEXT("sub/c.verse"),
				TEXT("verseonly/"),
				TEXT("\u251C\u2500\u2500 d.verse"),
				TEXT("\u2514\u2500\u2500 deep/e.verse"),
				TEXT(""),
				TEXT("4 directories, 6 files"),
			}, TEXT("\n"));
			TestEqual(TEXT("Tree matches"), Tree, Expected);
		});

		It(TEXT("stops at MaxDepth levels below the path, keeping a directory whose Verse lies below the limit"), [this]
		{
			WriteFixtureFile(TEXT("Maps/Island/MainIsland.txt"), TEXT("map\n"));

			FString Tree;
			ExceptionHandler->CallWithinScriptContext([&Tree]
			{
				Tree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(VerseSourceEditorSubsystemFileTests::TestMountRootBare(), 1);
			});
			ExpectNoException();
			TestTrue(TEXT("Directory whose .verse files are all below the limit is rendered"), Tree.Contains(TEXT("\nverseonly/\n")));
			TestFalse(TEXT("Directory with no .verse file at any depth is omitted"), Tree.Contains(TEXT("Maps/")));
			TestFalse(TEXT("Grandchild not rendered"), Tree.Contains(TEXT("d.verse")));
			TestTrue(TEXT("Counts cover rendered entries only"), Tree.EndsWith(TEXT("3 directories, 2 files")));
		});

		It(TEXT("renders the own package as a top-level entry from the root"), [this]
		{
			FString Tree;
			ExceptionHandler->CallWithinScriptContext([&Tree]
			{
				Tree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(TEXT(""), {});
			});
			ExpectNoException();
			TestTrue(TEXT("Own package heads the tree, labeled by its full path"), Tree.StartsWith(TEXT("/VerseSourceEditorSubsystemTest/\n")));
			TestTrue(TEXT("Package contents nested beneath it"), Tree.Contains(TEXT("\n\u251C\u2500\u2500 a.verse\n")));
			TestTrue(TEXT("Package counted as a directory"), Tree.EndsWith(TEXT("5 directories, 6 files")));
		});

		It(TEXT("lists files before subdirectories and joins a chain of single-entry directories into one line"), [this]
		{
			WriteFixtureFile(TEXT("order/zeta.verse"), TEXT("z\n"));
			WriteFixtureFile(TEXT("order/alpha/chain/deeper/y.verse"), TEXT("y\n"));

			FString Tree;
			FString ShallowTree;
			ExceptionHandler->CallWithinScriptContext([&Tree, &ShallowTree]
			{
				Tree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("order")), {});
				ShallowTree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("order")), 2);
			});
			ExpectNoException();

			const FString Expected = FString::Join(TArray<FString>{
				TEXT("zeta.verse"),
				TEXT("alpha/chain/deeper/y.verse"),
				TEXT(""),
				TEXT("3 directories, 2 files"),
			}, TEXT("\n"));
			TestEqual(TEXT("Tree matches"), Tree, Expected);
			TestTrue(TEXT("A chain cut by MaxDepth ends at the limit"), ShallowTree.Contains(TEXT("\nalpha/chain/\n")));
		});

		It(TEXT("uses the singular for a count of one"), [this]
		{
			FString OneDirectoryTree;
			FString OneFileTree;
			ExceptionHandler->CallWithinScriptContext([&OneDirectoryTree, &OneFileTree]
			{
				OneDirectoryTree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), {});
				OneFileTree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("mixed")), {});
			});
			ExpectNoException();
			TestTrue(TEXT("One directory"), OneDirectoryTree.EndsWith(TEXT("\n1 directory, 2 files")));
			TestTrue(TEXT("One file"), OneFileTree.EndsWith(TEXT("\n0 directories, 1 file")));
		});

		It(TEXT("rejects a MaxDepth below 1"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(VerseSourceEditorSubsystemFileTests::TestMountRootBare(), 0);
			});
			ExpectExceptionContains(TEXT("MaxDepth"));
		});

		It(TEXT("raises for a missing directory"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("does-not-exist")), {});
			});
			ExpectExceptionContains(TEXT("does not exist"));
		});
	});

	Describe(TEXT("ReadFile"), [this]
	{
		It(TEXT("reads the whole file, LF-normalized without a trailing newline"), [this]
		{
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Whole file"), Content, FString(TEXT("alpha\nhello world\ngamma")));
		});

		It(TEXT("preserves interior empty lines in a whole-file read"), [this]
		{
			WriteFixtureFile(TEXT("gaps.verse"), TEXT("a\n\n\nb\n"));
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("gaps.verse")), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Interior blanks kept, trailing newline dropped"),
				Content, FString(TEXT("a\n\n\nb")));
		});

		It(TEXT("normalizes CRLF to LF in a whole-file read"), [this]
		{
			WriteFixtureFile(TEXT("crlf.verse"), TEXT("a\r\nb\r\n"));
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("crlf.verse")), {});
			});
			ExpectNoException();
			TestEqual(TEXT("CRLF -> LF, no trailing newline"), Content, FString(TEXT("a\nb")));
		});

		It(TEXT("reads an empty file as an empty string"), [this]
		{
			WriteFixtureFile(TEXT("empty.verse"), TEXT(""));
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("empty.verse")), {});
			});
			ExpectNoException();
			TestEqual(TEXT("Empty file -> empty string"), Content, FString());
		});

		It(TEXT("reads a single line"), [this]
		{
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				// 0-indexed line 1 is "hello world"; the half-open span [1,0)..[1,11) is the whole line text.
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), FVerseSourceSpan{ 1, 0, 1, 11 });
			});
			ExpectNoException();
			TestEqual(TEXT("Line 1"), Content, FString(TEXT("hello world")));
		});

		It(TEXT("reads from a line to the end of file via the -1 sentinel"), [this]
		{
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				// {1,0,-1,0}: from line 1 to end of file. a.verse is "alpha\nhello world\ngamma\n".
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), FVerseSourceSpan{ 1, 0, -1, 0 });
			});
			ExpectNoException();
			TestEqual(TEXT("Line 1 to EOF"), Content, FString(TEXT("hello world\ngamma\n")));
		});

		It(TEXT("slices characters, round-tripping a SearchFiles match span"), [this]
		{
			TArray<FVerseSearchMatch> Matches;
			ExceptionHandler->CallWithinScriptContext([&Matches]
			{
				Matches = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("world"), /*bRegex=*/false, /*bCaseSensitive=*/false, VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), {});
			});
			ExpectNoException();
			TestEqual(TEXT("One match"), Matches.Num(), 1);
			if (Matches.Num() == 1)
			{
				const FVerseSourceSpan Span = Matches[0].Span;
				FString Content;
				ExceptionHandler->CallWithinScriptContext([&Content, &Span]
				{
					Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), Span);
				});
				ExpectNoException();
				TestEqual(TEXT("Round-tripped substring"), Content, FString(TEXT("world")));
			}
		});

		It(TEXT("substitutes invalid UTF-8 instead of failing"), [this]
		{
			WriteFixtureBytes(TEXT("bad.verse"), TArray<uint8>({ 0x41, 0xFF, 0x42 }));
			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("bad.verse")), {});
			});
			ExpectNoException();
			// FFileHelper::LoadFileToString decodes the invalid 0xFF byte to the replacement
			// character '?' (UNICODE_BOGUS_CHAR_CODEPOINT) rather than failing.
			TestEqual(TEXT("Invalid byte substituted"), Content, FString(TEXT("A?B")));
		});

		It(TEXT("raises for a non-.verse path"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("notes.txt")), {});
			});
			// ReadFile's read surface is .verse only; a .txt is rejected.
			ExpectExceptionContains(TEXT("not a Verse source file"));
		});

		It(TEXT("raises for a missing file"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("missing.verse")), {});
			});
			ExpectExceptionContains(TEXT("does not exist"));
		});

		It(TEXT("raises for a zero-width span"), [this]
		{
			// {0,0,0,0} is what a span object whose fields never bound resolves to: the key is present
			// so span mode is taken, but every field holds its default. It must not read as empty.
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), FVerseSourceSpan{ 0, 0, 0, 0 });
			});
			ExpectExceptionContains(TEXT("selects an empty region"));
		});

		It(TEXT("raises for an inverted span"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), FVerseSourceSpan{ 1, 5, 1, 2 });
			});
			ExpectExceptionContains(TEXT("selects an empty region"));
		});
	});

	Describe(TEXT("WriteFile"), [this]
	{
		It(TEXT("creates a new file (and parent directories)"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("newdir/x.verse")), TEXT("hello\n"), {}, true);
			});
			ExpectNoException();
			TestTrue(TEXT("File on disk"), FixtureFileExists(TEXT("newdir/x.verse")));
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("newdir/x.verse")), FString(TEXT("hello\n")));
		});

		It(TEXT("overwrites the whole file"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("replaced\n"), {}, false);
			});
			ExpectNoException();
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("a.verse")), FString(TEXT("replaced\n")));
		});

		It(TEXT("replaces a whole line via its span"), [this]
		{
			// a.verse line 1 is "hello world"; the half-open span [1,0)..[1,11) is exactly its text.
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("MID"), FVerseSourceSpan{ 1, 0, 1, 11 }, false);
			});
			ExpectNoException();
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("a.verse")),
				FString(TEXT("alpha\nMID\ngamma\n")));
		});

		It(TEXT("replaces a character span within a line"), [this]
		{
			// a.verse line 1 is "hello world"; replace only "world" ([1,6)..[1,11)).
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("WORLD"), FVerseSourceSpan{ 1, 6, 1, 11 }, false);
			});
			ExpectNoException();
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("a.verse")),
				FString(TEXT("alpha\nhello WORLD\ngamma\n")));
		});

		It(TEXT("replaces a span that crosses lines"), [this]
		{
			// Replace from line 0 char 3 ("alp|ha") through line 2 char 2 ("ga|mma") with "X".
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("X"), FVerseSourceSpan{ 0, 3, 2, 2 }, false);
			});
			ExpectNoException();
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("a.verse")),
				FString(TEXT("alpXmma\n")));
		});

		It(TEXT("inserts at the end-of-file append position via a zero-width span"), [this]
		{
			// a.verse has 3 lines (indices 0..2); line 3 == line count is the EOF append position. This is
			// the explicit line-count form; {-1,0,-1,0} is the line-count-free equivalent (tested below).
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("delta\n"), FVerseSourceSpan{ 3, 0, 3, 0 }, false);
			});
			ExpectNoException();
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("a.verse")),
				FString(TEXT("alpha\nhello world\ngamma\ndelta\n")));
		});

		It(TEXT("appends via the end-of-file sentinel span"), [this]
		{
			// {-1,0,-1,0} appends without needing the line count.
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("delta\n"), FVerseSourceSpan{ -1, 0, -1, 0 }, false);
			});
			ExpectNoException();
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("a.verse")),
				FString(TEXT("alpha\nhello world\ngamma\ndelta\n")));
		});

		It(TEXT("appends with raw concatenation (no separator inserted)"), [this]
		{
			// A file with no trailing newline: the appended text joins directly, no separator added.
			WriteFixtureFile(TEXT("nonewline.verse"), TEXT("abc"));
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("nonewline.verse")), TEXT("def"), FVerseSourceSpan{ -1, 0, -1, 0 }, false);
			});
			ExpectNoException();
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("nonewline.verse")), FString(TEXT("abcdef")));
		});

		It(TEXT("creates a missing file when appending with CreateIfMissing"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("appended.verse")), TEXT("hello\n"), FVerseSourceSpan{ -1, 0, -1, 0 }, true);
			});
			ExpectNoException();
			TestTrue(TEXT("File on disk"), FixtureFileExists(TEXT("appended.verse")));
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("appended.verse")), FString(TEXT("hello\n")));
		});

		It(TEXT("raises when appending to a missing file without CreateIfMissing"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("missing.verse")), TEXT("hello\n"), FVerseSourceSpan{ -1, 0, -1, 0 }, false);
			});
			ExpectExceptionContains(TEXT("Set bCreateIfMissing=true"));
		});

		It(TEXT("raises for a non-.verse path"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("notes.txt")), TEXT("x"), {}, true);
			});
			ExpectExceptionContains(TEXT("not a Verse source file"));
		});

		It(TEXT("raises for a missing file without CreateIfMissing"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("missing.verse")), TEXT("x"), {}, false);
			});
			ExpectExceptionContains(TEXT("does not exist"));
		});

		It(TEXT("raises when a span position is negative"), [this]
		{
			// A negative character (a -1 line is the EOF sentinel, so use the character to exercise this).
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("x"), FVerseSourceSpan{ 0, -1, 0, 0 }, false);
			});
			ExpectExceptionContains(TEXT("must not be negative"));
		});

		It(TEXT("raises when the span end is before its start"), [this]
		{
			// Same line, end character before start character.
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("x"), FVerseSourceSpan{ 1, 5, 1, 2 }, false);
			});
			ExpectExceptionContains(TEXT("before its start"));
		});

		It(TEXT("raises when the path is a directory"), [this]
		{
			IFileManager::Get().MakeDirectory(*FPaths::Combine(Root, TEXT("dir.verse")), /*Tree=*/ true);
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("dir.verse")), TEXT("x"), {}, true);
			});
			ExpectExceptionContains(TEXT("path is a directory"));
		});

		It(TEXT("raises for span replacement on a missing file"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("missing.verse")), TEXT("x"), FVerseSourceSpan{ 1, 0, 1, 0 }, true);
			});
			ExpectExceptionContains(TEXT("span replacement requires an existing file"));
		});

		It(TEXT("raises when the span start line is past EOF"), [this]
		{
			// a.verse has 3 lines; line 5 is past the EOF append position (3).
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("x"), FVerseSourceSpan{ 5, 0, 5, 0 }, false);
			});
			ExpectExceptionContains(TEXT("past the end of file"));
		});

		It(TEXT("raises when the span end line is past EOF"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("x"), FVerseSourceSpan{ 1, 0, 9, 0 }, false);
			});
			ExpectExceptionContains(TEXT("past the end of file"));
		});

		It(TEXT("raises when a span character is past the end of its line"), [this]
		{
			// a.verse line 0 is "alpha" (length 5); character 99 is past its end.
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("x"), FVerseSourceSpan{ 0, 0, 0, 99 }, false);
			});
			ExpectExceptionContains(TEXT("past the end of line"));
		});
	});

	Describe(TEXT("Replace"), [this]
	{
		It(TEXT("applies a single edit"), [this]
		{
			int32 ReplacedCount = 0;
			ExceptionHandler->CallWithinScriptContext([&ReplacedCount]
			{
				ReplacedCount = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("hello world"), TEXT("HOWDY"));
			});
			ExpectNoException();
			TestEqual(TEXT("Replacement count"), ReplacedCount, 1);
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("a.verse")),
				FString(TEXT("alpha\nHOWDY\ngamma\n")));
		});

		It(TEXT("replaces every occurrence when bReplaceAll is set"), [this]
		{
			WriteFixtureFile(TEXT("rep.verse"), TEXT("foo\nfoo\nbar\nfoo\n"));
			int32 ReplacedCount = 0;
			ExceptionHandler->CallWithinScriptContext([&ReplacedCount]
			{
				ReplacedCount = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("rep.verse")), TEXT("foo"), TEXT("baz"), /*bReplaceAll=*/ true);
			});
			ExpectNoException();
			TestEqual(TEXT("Replacement count"), ReplacedCount, 3);
			TestEqual(TEXT("All occurrences replaced"), ReadFixtureFile(TEXT("rep.verse")),
				FString(TEXT("baz\nbaz\nbar\nbaz\n")));
		});

		It(TEXT("raises when OldString is not found even with bReplaceAll"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("nonexistent-token"), TEXT("x"), /*bReplaceAll=*/ true);
			});
			ExpectExceptionContains(TEXT("not found"));
		});

		It(TEXT("applies successive edits in order"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("alpha"), TEXT("A"));
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("gamma"), TEXT("G"));
			});
			ExpectNoException();
			TestEqual(TEXT("Content"), ReadFixtureFile(TEXT("a.verse")),
				FString(TEXT("A\nhello world\nG\n")));
		});

		It(TEXT("normalizes a CRLF file to LF on save"), [this]
		{
			// SaveStringToFile writes the string's characters verbatim, so a \r\n literal lands as CRLF
			// bytes on disk. After editing one line, the WHOLE file must be LF -- not just the edited
			// span -- matching WriteFile.
			WriteFixtureFile(TEXT("crlf.verse"), TEXT("alpha\r\nhello world\r\ngamma\r\n"));

			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("crlf.verse")), TEXT("hello world"), TEXT("HOWDY"));
			});
			ExpectNoException();

			const FString Saved = ReadFixtureFile(TEXT("crlf.verse"));
			TestFalse(TEXT("No carriage returns remain"), Saved.Contains(TEXT("\r")));
			TestEqual(TEXT("Content is fully LF"), Saved, FString(TEXT("alpha\nHOWDY\ngamma\n")));
		});

		It(TEXT("raises for a non-.verse path"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("notes.txt")), TEXT("hello"), TEXT("x"));
			});
			ExpectExceptionContains(TEXT("not a Verse source file"));
		});

		It(TEXT("raises when OldString is not found"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("not-present"), TEXT("x"));
			});
			ExpectExceptionContains(TEXT("not found"));
		});

		It(TEXT("raises when OldString matches multiple locations"), [this]
		{
			WriteFixtureFile(TEXT("dup.verse"), TEXT("token\ntoken\n"));
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("dup.verse")), TEXT("token"), TEXT("x"));
			});
			ExpectExceptionContains(TEXT("multiple locations"));
		});

		It(TEXT("raises when OldString is empty"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT(""), TEXT("x"));
			});
			ExpectExceptionContains(TEXT("OldString must not be empty"));
		});

		It(TEXT("raises when NewString is identical to OldString"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("hello world"), TEXT("hello world"));
			});
			ExpectExceptionContains(TEXT("identical to OldString"));
			TestEqual(TEXT("File is untouched"), ReadFixtureFile(TEXT("a.verse")),
				FString(TEXT("alpha\nhello world\ngamma\n")));
		});

		It(TEXT("raises when NewString differs from OldString only by line endings"), [this]
		{
			// SaveStringToFile writes the string's characters verbatim, so a \r\n literal lands as CRLF
			// bytes on disk.
			WriteFixtureFile(TEXT("crlf.verse"), TEXT("alpha\r\nhello world\r\ngamma\r\n"));
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("crlf.verse")),
					TEXT("alpha\r\nhello world"), TEXT("alpha\nhello world"));
			});
			// Both normalize to the same text, so this is the identity guard firing on inputs that are not
			// literally equal.
			ExpectExceptionContains(TEXT("identical to OldString"));
			// The raise precedes the whole-file LF normalization for the CRLF file not to come back
			// rewritten despite the error promising otherwise.
			TestEqual(TEXT("File bytes are untouched"), ReadFixtureFile(TEXT("crlf.verse")),
				FString(TEXT("alpha\r\nhello world\r\ngamma\r\n")));
		});

		It(TEXT("raises for a missing file"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("missing.verse")), TEXT("a"), TEXT("b"));
			});
			ExpectExceptionContains(TEXT("does not exist"));
		});

		It(TEXT("raises when the path is a directory"), [this]
		{
			IFileManager::Get().MakeDirectory(*FPaths::Combine(Root, TEXT("dir.verse")), /*Tree=*/ true);
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("dir.verse")), TEXT("a"), TEXT("b"));
			});
			ExpectExceptionContains(TEXT("path is a directory"));
		});
	});

	Describe(TEXT("Delete"), [this]
	{
		It(TEXT("deletes a .verse file"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Delete(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), false);
			});
			ExpectNoException();
			TestFalse(TEXT("Gone"), FixtureFileExists(TEXT("a.verse")));
		});

		It(TEXT("deletes a directory whose subtree is all .verse"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Delete(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), true);
			});
			ExpectNoException();
			TestFalse(TEXT("Gone"), FixtureDirExists(TEXT("verseonly")));
		});

		It(TEXT("raises for a non-.verse file"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Delete(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("notes.txt")), false);
			});
			ExpectExceptionContains(TEXT("not a Verse source file"));
			TestTrue(TEXT("Still on disk"), FixtureFileExists(TEXT("notes.txt")));
		});

		It(TEXT("raises for a directory containing non-.verse files"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Delete(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("mixed")), true);
			});
			ExpectExceptionContains(TEXT("non-Verse files"));
			TestTrue(TEXT("Still on disk"), FixtureDirExists(TEXT("mixed")));
		});

#if PLATFORM_WINDOWS
		It(TEXT("raises for a directory whose subtree holds a junction and leaves the junction target untouched"), [this]
		{
			ExpectJunctionInsideSubtreeIsRefused([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Delete(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), true);
			});
		});
#endif

		It(TEXT("raises when refusing to delete the workspace root"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Delete(TEXT(""), true);
			});
			ExpectExceptionContains(TEXT("workspace root"));
		});

		It(TEXT("raises for a non-empty directory without Recursive"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Delete(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), false);
			});
			ExpectExceptionContains(TEXT("non-empty directory"));
		});
	});

	Describe(TEXT("Move"), [this]
	{
		It(TEXT("moves a .verse file"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("moved.verse")));
			});
			ExpectNoException();
			TestFalse(TEXT("Source gone"), FixtureFileExists(TEXT("a.verse")));
			TestTrue(TEXT("Destination present"), FixtureFileExists(TEXT("moved.verse")));
		});

		It(TEXT("moves a directory whose subtree is all .verse"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly2")));
			});
			ExpectNoException();
			TestTrue(TEXT("Destination present"), FixtureFileExists(TEXT("verseonly2/deep/e.verse")));
		});

		It(TEXT("raises when the destination is not a .verse path"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("moved.txt")));
			});
			ExpectExceptionContains(TEXT("not a Verse source file"));
		});

		It(TEXT("raises for a directory containing non-.verse files"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("mixed")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("mixed2")));
			});
			ExpectExceptionContains(TEXT("non-Verse files"));
		});

#if PLATFORM_WINDOWS
		It(TEXT("raises for a directory whose subtree holds a junction and leaves the junction target untouched"), [this]
		{
			ExpectJunctionInsideSubtreeIsRefused([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly2")));
			}, TEXT("verseonly2"));
		});
#endif

		It(TEXT("raises when the destination already exists"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("b.verse")));
			});
			ExpectExceptionContains(TEXT("already exists"));
		});

		It(TEXT("raises and creates no folder when the destination parent does not exist"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("missing/moved.verse")));
			});
			ExpectExceptionContains(TEXT("parent folder of destination"));
			TestFalse(TEXT("Missing folder not created"), FixtureDirExists(TEXT("missing")));
			TestTrue(TEXT("Source still present"), FixtureFileExists(TEXT("a.verse")));
		});

		It(TEXT("moves a .verse file into an existing nested folder"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly/deep/moved.verse")));
			});
			ExpectNoException();
			TestFalse(TEXT("Source gone"), FixtureFileExists(TEXT("a.verse")));
			TestTrue(TEXT("Destination present"), FixtureFileExists(TEXT("verseonly/deep/moved.verse")));
		});
	});

	Describe(TEXT("Copy"), [this]
	{
		It(TEXT("copies a .verse file"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("copy.verse")), false);
			});
			ExpectNoException();
			TestTrue(TEXT("Source present"), FixtureFileExists(TEXT("a.verse")));
			TestTrue(TEXT("Destination present"), FixtureFileExists(TEXT("copy.verse")));
			TestEqual(TEXT("Content copied"), ReadFixtureFile(TEXT("copy.verse")),
				ReadFixtureFile(TEXT("a.verse")));
		});

		It(TEXT("recursively copies a directory whose subtree is all .verse"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("vcopy")), true);
			});
			ExpectNoException();
			TestTrue(TEXT("Top-level file copied"), FixtureFileExists(TEXT("vcopy/d.verse")));
			TestTrue(TEXT("Nested file copied"), FixtureFileExists(TEXT("vcopy/deep/e.verse")));
			// Content (not just existence) round-trips, guarding the dest-path rewrite.
			TestEqual(TEXT("Nested file content copied"),
				ReadFixtureFile(TEXT("vcopy/deep/e.verse")), FString(TEXT("ve\n")));
		});

		It(TEXT("preserves an empty subdirectory when copying a directory"), [this]
		{
			WriteFixtureFile(TEXT("ctree/a.verse"), TEXT("a\n"));
			IFileManager::Get().MakeDirectory(*FPaths::Combine(Root, TEXT("ctree/emptysub")), /*Tree=*/ true);
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("ctree")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("ctree_copy")), true);
			});
			ExpectNoException();
			TestTrue(TEXT("File copied"), FixtureFileExists(TEXT("ctree_copy/a.verse")));
			TestTrue(TEXT("Empty subdir preserved"), FixtureDirExists(TEXT("ctree_copy/emptysub")));
		});

		It(TEXT("raises for a directory source without Recursive"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("vcopy")), false);
			});
			ExpectExceptionContains(TEXT("bRecursive=true"));
		});

		It(TEXT("raises for a directory containing non-.verse files"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("mixed")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("mcopy")), true);
			});
			ExpectExceptionContains(TEXT("non-Verse files"));
		});

#if PLATFORM_WINDOWS
		It(TEXT("raises for a directory whose subtree holds a junction and leaves the junction target untouched"), [this]
		{
			ExpectJunctionInsideSubtreeIsRefused([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("vcopy")), true);
			}, TEXT("vcopy"));
		});
#endif

		It(TEXT("raises when the destination is not a .verse path"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("copy.txt")), false);
			});
			ExpectExceptionContains(TEXT("not a Verse source file"));
		});

		It(TEXT("raises when the destination already exists"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("b.verse")), false);
			});
			ExpectExceptionContains(TEXT("already exists"));
		});

		It(TEXT("raises when the source does not exist"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("nope.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("copy.verse")), false);
			});
			ExpectExceptionContains(TEXT("does not exist"));
		});

		It(TEXT("raises and creates no folder when the destination parent does not exist"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("missing/copy.verse")), false);
			});
			ExpectExceptionContains(TEXT("parent folder of destination"));
			TestFalse(TEXT("Missing folder not created"), FixtureDirExists(TEXT("missing")));
			TestTrue(TEXT("Source still present"), FixtureFileExists(TEXT("a.verse")));
		});

		It(TEXT("raises and creates no folder when a directory copy destination parent does not exist"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("missing/vcopy")), true);
			});
			ExpectExceptionContains(TEXT("parent folder of destination"));
			TestFalse(TEXT("Missing folder not created"), FixtureDirExists(TEXT("missing")));
		});

		It(TEXT("copies a .verse file into an existing nested folder"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("verseonly/deep/copy.verse")), false);
			});
			ExpectNoException();
			TestTrue(TEXT("Destination present"), FixtureFileExists(TEXT("verseonly/deep/copy.verse")));
		});
	});

	Describe(TEXT("CreateDirectory"), [this]
	{
		It(TEXT("creates a nested directory tree"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().CreateDirectory(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("x/y/z")));
			});
			ExpectNoException();
			TestTrue(TEXT("Created"), FixtureDirExists(TEXT("x/y/z")));
		});

		It(TEXT("is idempotent on an existing directory"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().CreateDirectory(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("sub")));
			});
			ExpectNoException();
			TestTrue(TEXT("Idempotent"), FixtureDirExists(TEXT("sub")));
		});

		It(TEXT("raises when the path is an existing file"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().CreateDirectory(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")));
			});
			ExpectExceptionContains(TEXT("is a file"));
		});
	});

	// Every file tool must reject the call when no project is active. The helper clears the
	// workspace-root override (so no project resolves) and asserts the shared error.
	Describe(TEXT("with no active project"), [this]
	{
		It(TEXT("SearchFiles raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().SearchFiles(TEXT("hello"), /*bRegex=*/false, /*bCaseSensitive=*/false, TEXT(""), {});
			});
		});

		It(TEXT("ListFiles raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT(""), false);
			});
		});

		It(TEXT("FileTree raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(TEXT(""), {});
			});
		});

		It(TEXT("ReadFile raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), {});
			});
		});

		It(TEXT("WriteFile raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("x"), {}, true);
			});
		});

		It(TEXT("Replace raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), TEXT("alpha"), TEXT("A"));
			});
		});

		It(TEXT("Delete raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Delete(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), false);
			});
		});

		It(TEXT("Move raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("moved.verse")));
			});
		});

		It(TEXT("Copy raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("copy.verse")), false);
			});
		});

		It(TEXT("CreateDirectory raises"), [this]
		{
			ExpectNoActiveProjectError([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().CreateDirectory(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("x/y/z")));
			});
		});
	});

	// Containment: a path must never reach a file outside the project root. Covers the escape forms a model
	// might pass -- "../" traversal, an absolute filesystem path, and Windows backslash traversal -- against
	// every path-taking tool, asserting the out-of-root sentinel is never read, written, moved, copied or
	// deleted. None of these is a valid mounted Verse path, so ResolveVersePath refuses them (either "not
	// under a mounted Verse content root", or "escapes the project's Verse content root" for a form that
	// maps under the mount then collapses outside it); the invariant under test is the refusal plus
	// unchanged disk state, not the exact message.
	Describe(TEXT("path containment"), [this]
	{
		It(TEXT("ReadFile cannot read a file outside the workspace root"), [this]
		{
			const FString Sentinel = CreateOutsideSentinel(TEXT("outside_read.verse"), TEXT("secret\n"));
			const TArray<FString> EscapePaths = {
				TEXT("../outside_read.verse"),
				Sentinel,                          // absolute path
				TEXT("..\\outside_read.verse"),    // backslash traversal
			};
			for (const FString& EscapePath : EscapePaths)
			{
				FString Content = TEXT("UNSET");
				ExceptionHandler->CallWithinScriptContext([&Content, &EscapePath]
				{
					Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(EscapePath, {});
				});
				TestTrue(
					*FString::Printf(TEXT("ReadFile('%s') refused (raised an exception)"), *EscapePath),
					!ExceptionHandler->GetCapturedMessage().IsEmpty());
				ExceptionHandler.Reset();
				ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
				TestTrue(
					*FString::Printf(TEXT("ReadFile('%s') returned no file contents"), *EscapePath),
					Content.IsEmpty());
			}
			DeleteAbsolute(Sentinel);
		});

#if PLATFORM_WINDOWS
		It(TEXT("ReadFile and WriteFile refuse a path through a directory junction and name the link"), [this]
		{
			FString Link;
			FString TargetDir;
			if (!PlantJunctionToOutsideDirectory(TEXT("linked"), Link, TargetDir))
			{
				return;
			}
			const FString TargetFile = FPaths::Combine(TargetDir, TEXT("outside.verse"));

			FString Content = TEXT("UNSET");
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("linked/outside.verse")), {});
			});
			ExpectExceptionContains(TEXT("symbolic link"));
			TestTrue(TEXT("Read nothing through the junction"), Content.IsEmpty());

			ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
			ExceptionHandler->CallWithinScriptContext([]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("linked/intruder.verse")), TEXT("intruder\n"), {}, /*bCreateIfMissing=*/ true);
			});
			ExpectExceptionContains(TEXT("symbolic link"));
			TestFalse(TEXT("Nothing written through the junction"), AbsoluteFileExists(FPaths::Combine(TargetDir, TEXT("intruder.verse"))));
			TestEqual(TEXT("Junction target untouched"), ReadAbsoluteFile(TargetFile), FString(TEXT("outside\n")));

			RemoveJunctionAndTarget(Link, TargetDir);
		});
#endif

		It(TEXT("WriteFile cannot create a file outside the workspace root"), [this]
		{
			const FString Target = OutsideRootAbsolutePath(TEXT("outside_write.verse"));
			DeleteAbsolute(Target);
			const TArray<FString> EscapePaths = {
				TEXT("../outside_write.verse"),
				Target,
				TEXT("..\\outside_write.verse"),
			};
			for (const FString& EscapePath : EscapePaths)
			{
				ExceptionHandler->CallWithinScriptContext([&EscapePath]
				{
					VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().WriteFile(EscapePath, TEXT("intruder\n"), {}, true);
				});
				TestTrue(
					*FString::Printf(TEXT("WriteFile('%s') refused"), *EscapePath),
					!ExceptionHandler->GetCapturedMessage().IsEmpty());
				ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
			}
			TestFalse(TEXT("No file was created outside the root"), AbsoluteFileExists(Target));
			DeleteAbsolute(Target);
		});

		It(TEXT("Replace cannot edit a file outside the workspace root"), [this]
		{
			const FString Sentinel = CreateOutsideSentinel(TEXT("outside_edit.verse"), TEXT("alpha\nbeta\n"));
			const TArray<FString> EscapePaths = {
				TEXT("../outside_edit.verse"),
				Sentinel,
				TEXT("..\\outside_edit.verse"),
			};
			for (const FString& EscapePath : EscapePaths)
			{
				ExceptionHandler->CallWithinScriptContext([&EscapePath]
				{
					VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Replace(EscapePath, TEXT("alpha"), TEXT("HACKED"));
				});
				TestTrue(
					*FString::Printf(TEXT("Replace('%s') refused"), *EscapePath),
					!ExceptionHandler->GetCapturedMessage().IsEmpty());
				ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
			}
			TestEqual(TEXT("Outside file is unchanged"), ReadAbsoluteFile(Sentinel), FString(TEXT("alpha\nbeta\n")));
			DeleteAbsolute(Sentinel);
		});

		It(TEXT("Delete cannot delete a file outside the workspace root"), [this]
		{
			const FString Sentinel = CreateOutsideSentinel(TEXT("outside_delete.verse"), TEXT("keepme\n"));
			const TArray<FString> EscapePaths = {
				TEXT("../outside_delete.verse"),
				Sentinel,
				TEXT("..\\outside_delete.verse"),
			};
			for (const FString& EscapePath : EscapePaths)
			{
				ExceptionHandler->CallWithinScriptContext([&EscapePath]
				{
					VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Delete(EscapePath, false);
				});
				TestTrue(
					*FString::Printf(TEXT("Delete('%s') refused"), *EscapePath),
					!ExceptionHandler->GetCapturedMessage().IsEmpty());
				ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
			}
			TestTrue(TEXT("Outside file still exists"), AbsoluteFileExists(Sentinel));
			DeleteAbsolute(Sentinel);
		});

		It(TEXT("Move cannot move a file out of the workspace root"), [this]
		{
			const FString Target = OutsideRootAbsolutePath(TEXT("outside_move.verse"));
			DeleteAbsolute(Target);
			const TArray<FString> EscapeDests = {
				TEXT("../outside_move.verse"),
				Target,
				TEXT("..\\outside_move.verse"),
			};
			for (const FString& EscapeDest : EscapeDests)
			{
				ExceptionHandler->CallWithinScriptContext([this, &EscapeDest]
				{
					VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), EscapeDest);
				});
				TestTrue(
					*FString::Printf(TEXT("Move(-> '%s') refused"), *EscapeDest),
					!ExceptionHandler->GetCapturedMessage().IsEmpty());
				ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
			}
			TestFalse(TEXT("Nothing was moved outside the root"), AbsoluteFileExists(Target));
			TestTrue(TEXT("Source a.verse is untouched"), FixtureFileExists(TEXT("a.verse")));
			DeleteAbsolute(Target);
		});

		It(TEXT("Move cannot move a file in from outside the workspace root"), [this]
		{
			const FString Sentinel = CreateOutsideSentinel(TEXT("outside_movein.verse"), TEXT("ext\n"));
			ExceptionHandler->CallWithinScriptContext([this, &Sentinel]
			{
				VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Move(Sentinel, VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("movedin.verse")));
			});
			TestTrue(TEXT("Move from outside refused"), !ExceptionHandler->GetCapturedMessage().IsEmpty());
			ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
			TestTrue(TEXT("Outside source still exists"), AbsoluteFileExists(Sentinel));
			TestFalse(TEXT("No file was moved into the root"), FixtureFileExists(TEXT("movedin.verse")));
			DeleteAbsolute(Sentinel);
		});

		It(TEXT("Copy cannot copy a file out of the workspace root"), [this]
		{
			const FString Target = OutsideRootAbsolutePath(TEXT("outside_copy.verse"));
			DeleteAbsolute(Target);
			const TArray<FString> EscapeDests = {
				TEXT("../outside_copy.verse"),
				Target,
				TEXT("..\\outside_copy.verse"),
			};
			for (const FString& EscapeDest : EscapeDests)
			{
				ExceptionHandler->CallWithinScriptContext([this, &EscapeDest]
				{
					VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemFileTests::ToVirtualVersePath(TEXT("a.verse")), EscapeDest, false);
				});
				TestTrue(
					*FString::Printf(TEXT("Copy(-> '%s') refused"), *EscapeDest),
					!ExceptionHandler->GetCapturedMessage().IsEmpty());
				ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
			}
			TestFalse(TEXT("Nothing was copied outside the root"), AbsoluteFileExists(Target));
			DeleteAbsolute(Target);
		});

		It(TEXT("ListFiles cannot list a directory outside the workspace root"), [this]
		{
			const TArray<FString> EscapePaths = {
				TEXT(".."),
				FPaths::GetPath(Root),             // absolute path to the parent
				TEXT("..\\"),
			};
			for (const FString& EscapePath : EscapePaths)
			{
				TArray<FVerseFileEntry> Entries;
				ExceptionHandler->CallWithinScriptContext([&Entries, &EscapePath]
				{
					Entries = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().ListFiles(EscapePath, false);
				});
				TestTrue(
					*FString::Printf(TEXT("ListFiles('%s') refused"), *EscapePath),
					!ExceptionHandler->GetCapturedMessage().IsEmpty());
				ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
				TestEqual(
					*FString::Printf(TEXT("ListFiles('%s') returned no entries"), *EscapePath),
					Entries.Num(), 0);
			}
		});

		It(TEXT("FileTree cannot render a directory outside the workspace root"), [this]
		{
			const TArray<FString> EscapePaths = {
				TEXT(".."),
				FPaths::GetPath(Root),
				TEXT("..\\"),
			};
			for (const FString& EscapePath : EscapePaths)
			{
				FString Tree;
				ExceptionHandler->CallWithinScriptContext([&Tree, &EscapePath]
				{
					Tree = VerseSourceEditorSubsystemFileTests::GetVerseSourceEditorSubsystem().FileTree(EscapePath, {});
				});
				TestTrue(*FString::Printf(TEXT("FileTree('%s') refused"), *EscapePath), !ExceptionHandler->GetCapturedMessage().IsEmpty());
				ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
				TestTrue(*FString::Printf(TEXT("FileTree('%s') returned nothing"), *EscapePath), Tree.IsEmpty());
			}
		});
	});
}

#endif
