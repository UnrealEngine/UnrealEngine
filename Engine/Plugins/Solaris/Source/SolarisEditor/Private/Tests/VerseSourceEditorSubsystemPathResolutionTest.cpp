// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseSourceEditorSubsystem.h"

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Editor.h"
#include "VerseWorkspaceFolder.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace VerseSourceEditorSubsystemPathResolutionTests
{
	// The live subsystem the tools run on. A free function so the no-capture tool-call lambdas below can reach it.
	static UVerseSourceEditorSubsystem& GetVerseSourceEditorSubsystem()
	{
		return *GEditor->GetEditorSubsystem<UVerseSourceEditorSubsystem>();
	}

	const EAutomationTestFlags PathResolutionTestFlags =
		EAutomationTestFlags::EditorContext |
		EAutomationTestFlags::ProductFilter |
		EAutomationTestFlags::CriticalPriority;

	// The project's fixture tree mounts here; a SECOND, separate tree mounts at OtherMountRoot to prove the
	// tools refuse to reach a different mount even though it is a valid Verse content root.
	const TCHAR* const ProjectMountRoot = TEXT("/VerseSourceEditorSubsystemPathResTest/");
	const TCHAR* const OtherMountRoot = TEXT("/VerseSourceEditorSubsystemPathResOther/");

	// Virtual Verse path under the project mount for a fixture-relative path; "" stays "" (the root sentinel).
	static FString ToVirtualVersePath(const FString& RelativePath)
	{
		return RelativePath.IsEmpty() ? FString() : FString(ProjectMountRoot) + RelativePath;
	}
}

// Exercises the virtual-path resolution layer specifically: mounted-package-path -> filesystem resolution,
// project-root confinement across mounts, the "" root sentinel, the dotted-snippet round-trip, and the
// shape of reported virtual paths. Each test mounts a fresh transient project tree (and a separate "other"
// tree) and points the workspace-root override at the project tree.
BEGIN_DEFINE_SPEC(FVerseSourceEditorSubsystemPathResolutionSpec, "Solaris.VerseSourceEditorSubsystem.PathResolution", VerseSourceEditorSubsystemPathResolutionTests::PathResolutionTestFlags)

	FString FixtureBase; // parent of both trees, so one can be reached from the other with "../"
	FString Root;        // the project's Verse content root (mounted at ProjectMountRoot)
	FString OtherRoot;   // a separate content root (mounted at OtherMountRoot), outside the project
	TUniquePtr<FScopedScriptExceptionCapture> ExceptionHandler;

	void WriteFile(const FString& AbsoluteDir, const FString& RelativePath, const FString& Content)
	{
		const FString Absolute = FPaths::Combine(AbsoluteDir, RelativePath);
		IFileManager::Get().MakeDirectory(*FPaths::GetPath(Absolute), /*Tree=*/ true);
		FFileHelper::SaveStringToFile(Content, *Absolute, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	bool ProjectFileExists(const FString& RelativePath) const
	{
		return IFileManager::Get().FileExists(*FPaths::Combine(Root, RelativePath));
	}

	void SetupFixture()
	{
		// Both trees share one parent, so "<project mount>/../other/secret.verse" names the file actually
		// seeded below. Generating a GUID per tree instead would point that escape at a path that never
		// existed, and the confinement test would pass on "file does not exist" whether or not the
		// containment check was doing anything.
		FixtureBase = FPaths::ConvertRelativePathToFull(FPaths::Combine(
			FPaths::AutomationTransientDir(), TEXT("VerseSourceEditorSubsystemPathRes"), FGuid::NewGuid().ToString()));
		FPaths::NormalizeDirectoryName(FixtureBase);
		Root = FPaths::Combine(FixtureBase, TEXT("project"));
		OtherRoot = FPaths::Combine(FixtureBase, TEXT("other"));
		IFileManager::Get().MakeDirectory(*Root, /*Tree=*/ true);
		IFileManager::Get().MakeDirectory(*OtherRoot, /*Tree=*/ true);

		WriteFile(Root, TEXT("a.verse"), TEXT("alpha\n"));
		WriteFile(Root, TEXT("sub/c.verse"), TEXT("nested\n"));
		WriteFile(Root, TEXT("pkg.sub.verse"), TEXT("dotted\n"));   // a multi-dot snippet name
		WriteFile(OtherRoot, TEXT("secret.verse"), TEXT("secret\n"));

		FPackageName::RegisterMountPoint(VerseSourceEditorSubsystemPathResolutionTests::ProjectMountRoot, Root);
		FPackageName::RegisterMountPoint(VerseSourceEditorSubsystemPathResolutionTests::OtherMountRoot, OtherRoot);
		VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().SetWorkspaceRootOverrideForTesting(Root);

		// Isolate the read-only mounts from any real project's workspace: the workspace-root override does not
		// reach the second resolver, so a live project's folders would otherwise appear as extra top-level
		// mounts in a root listing. An empty folder list makes R2 contribute nothing (the fixture folder cases
		// live in the file spec).
		VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().SetWorkspaceFoldersOverrideForTesting(TArray<FVerseWorkspaceFolder>());
	}

	void TeardownFixture()
	{
		VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().SetWorkspaceRootOverrideForTesting(FString());
		VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().SetWorkspaceFoldersOverrideForTesting(TOptional<TArray<FVerseWorkspaceFolder>>());
		FPackageName::UnRegisterMountPoint(VerseSourceEditorSubsystemPathResolutionTests::ProjectMountRoot, Root);
		FPackageName::UnRegisterMountPoint(VerseSourceEditorSubsystemPathResolutionTests::OtherMountRoot, OtherRoot);
		if (!FixtureBase.IsEmpty())
		{
			IFileManager::Get().DeleteDirectory(*FixtureBase, /*RequireExists=*/ false, /*Tree=*/ true);
		}
		FixtureBase.Reset();
		Root.Reset();
		OtherRoot.Reset();
	}

	FString ExceptionText() const
	{
		return ExceptionHandler.IsValid() ? ExceptionHandler->GetCapturedMessage() : FString();
	}

	void ResetHandler()
	{
		ExceptionHandler = MakeUnique<FScopedScriptExceptionCapture>();
	}

END_DEFINE_SPEC(FVerseSourceEditorSubsystemPathResolutionSpec)

void FVerseSourceEditorSubsystemPathResolutionSpec::Define()
{
	BeforeEach([this]
	{
		SetupFixture();
		ResetHandler();
	});

	AfterEach([this]
	{
		TeardownFixture();
	});

	// Symlink rejection (ValidateNoSymlinkBeneathRoot) is exercised by the FileTools spec's "path containment"
	// cases, which plant a directory junction; this spec covers the lexical containment.

	Describe(TEXT("confinement"), [this]
	{
		It(TEXT("refuses a path under a different mount, even a valid content root"), [this]
		{
			// "/VerseSourceEditorSubsystemPathResOther/secret.verse" resolves to a real file under OtherRoot, but OtherRoot
			// is outside the project's Verse root, so the tool must refuse and read nothing.
			FString Content = TEXT("UNSET");
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().ReadFile(FString(VerseSourceEditorSubsystemPathResolutionTests::OtherMountRoot) + TEXT("secret.verse"), {});
			});
			TestTrue(TEXT("Refused (raised)"), !ExceptionText().IsEmpty());
			TestTrue(TEXT("Read nothing"), Content.IsEmpty());
			TestTrue(TEXT("Foreign file untouched"),
				IFileManager::Get().FileExists(*FPaths::Combine(OtherRoot, TEXT("secret.verse"))));
		});

		It(TEXT("refuses a path under no mounted content root"), [this]
		{
			// A path under no mount resolves through neither Content nor the workspace folder cascade, so the
			// read is refused. The refusal wording varies (Content miss vs. full-cascade miss), so assert only
			// that it raised, matching the message-agnostic style of the sibling confinement tests.
			FString Content = TEXT("UNSET");
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().ReadFile(TEXT("/NoSuchMount/x.verse"), {});
			});
			TestTrue(TEXT("Refused (raised)"), !ExceptionText().IsEmpty());
			TestTrue(TEXT("Read nothing"), Content.IsEmpty());
		});

		It(TEXT("refuses a mount-relative path that escapes the project root"), [this]
		{
			// Resolves under the project mount, then "../" collapses to a sibling outside the project root.
			// The escape names a file that really is there (asserted first), so the refusal can only come from
			// the containment check -- not from the path happening not to exist.
			TestTrue(TEXT("Escape target exists to be refused"),
				IFileManager::Get().FileExists(*FPaths::Combine(OtherRoot, TEXT("secret.verse"))));

			FString Content = TEXT("UNSET");
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().ReadFile(FString(VerseSourceEditorSubsystemPathResolutionTests::ProjectMountRoot) + TEXT("../other/secret.verse"), {});
			});
			TestTrue(TEXT("Refused (raised)"), !ExceptionText().IsEmpty());
			TestTrue(TEXT("Read nothing"), Content.IsEmpty());
			TestFalse(TEXT("Foreign content did not leak"), Content.Contains(TEXT("secret")));
		});
	});

	Describe(TEXT("round-trip"), [this]
	{
		It(TEXT("round-trips a multi-dot snippet name through ListFiles -> ReadFile"), [this]
		{
			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries]
			{
				Entries = VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT(""), true);
			});
			TestTrue(TEXT("Listing succeeded"), ExceptionText().IsEmpty());
			ResetHandler();

			TArray<FString> Names;
			for (const FVerseFileEntry& Entry : Entries)
			{
				Names.Add(Entry.Name);
			}
			// The dotted name survives the filename->package round-trip (AllowDots), with ".verse" reattached.
			TestTrue(TEXT("Dotted snippet listed by its virtual path"), Names.Contains(VerseSourceEditorSubsystemPathResolutionTests::ToVirtualVersePath(TEXT("pkg.sub.verse"))));

			FString Content;
			ExceptionHandler->CallWithinScriptContext([&Content]
			{
				Content = VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().ReadFile(VerseSourceEditorSubsystemPathResolutionTests::ToVirtualVersePath(TEXT("pkg.sub.verse")), {});
			});
			TestTrue(TEXT("Read succeeded"), ExceptionText().IsEmpty());
			TestEqual(TEXT("Round-tripped content"), Content, FString(TEXT("dotted")));
		});

		It(TEXT("resolves the bare mount root (no trailing slash, no subpath)"), [this]
		{
			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([this, &Entries]
			{
				// ProjectMountRoot has a trailing '/'; strip it to pass the bare "/VerseSourceEditorSubsystemPathResTest".
				FString Bare = VerseSourceEditorSubsystemPathResolutionTests::ProjectMountRoot;
				Bare.RemoveFromEnd(TEXT("/"));
				Entries = VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().ListFiles(Bare, false);
			});
			TestTrue(TEXT("Bare mount root resolved"), ExceptionText().IsEmpty());
			TestTrue(TEXT("Listing is non-empty"), Entries.Num() > 0);
		});
	});

	Describe(TEXT("reported paths"), [this]
	{
		It(TEXT("are virtual, single-slash, and under the project mount root"), [this]
		{
			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries]
			{
				Entries = VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT(""), true);
			});
			TestTrue(TEXT("Listing succeeded"), ExceptionText().IsEmpty());
			TestTrue(TEXT("Listing is non-empty"), Entries.Num() > 0);

			// The own-package mount entry is the bare mount root (a package path carries no trailing slash);
			// its descendants carry the trailing-slash prefix.
			FString BareMountRoot = VerseSourceEditorSubsystemPathResolutionTests::ProjectMountRoot;
			BareMountRoot.RemoveFromEnd(TEXT("/"));
			for (const FVerseFileEntry& Entry : Entries)
			{
				TestTrue(
					*FString::Printf(TEXT("Is the mount root or under it: %s"), *Entry.Name),
					Entry.Name == BareMountRoot
						|| Entry.Name.StartsWith(VerseSourceEditorSubsystemPathResolutionTests::ProjectMountRoot));
				TestFalse(
					*FString::Printf(TEXT("Has no '//': %s"), *Entry.Name),
					Entry.Name.Contains(TEXT("//")));
			}

			TArray<FString> Names;
			for (const FVerseFileEntry& Entry : Entries)
			{
				Names.Add(Entry.Name);
			}
			TestTrue(TEXT("Nested file reported by full virtual path"), Names.Contains(VerseSourceEditorSubsystemPathResolutionTests::ToVirtualVersePath(TEXT("sub/c.verse"))));
		});
	});

	Describe(TEXT("root sentinel"), [this]
	{
		It(TEXT("lists the project root for an empty path"), [this]
		{
			TArray<FVerseFileEntry> Entries;
			ExceptionHandler->CallWithinScriptContext([&Entries]
			{
				Entries = VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().ListFiles(TEXT(""), false);
			});
			TestTrue(TEXT("Root listing succeeded"), ExceptionText().IsEmpty());
			TestTrue(TEXT("Root listing is non-empty"), Entries.Num() > 0);
		});

		It(TEXT("refuses a Move whose destination is the project root"), [this]
		{
			// "" resolves to the project root (a directory), not a valid .verse destination, so the tool must
			// refuse rather than touch the root. The refusal fires on the destination .verse-path check.
			ExceptionHandler->CallWithinScriptContext([this]
			{
				VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().Move(VerseSourceEditorSubsystemPathResolutionTests::ToVirtualVersePath(TEXT("a.verse")), TEXT(""));
			});
			TestTrue(TEXT("Refused (raised)"), !ExceptionText().IsEmpty());
			TestTrue(TEXT("Source untouched"), ProjectFileExists(TEXT("a.verse")));
		});

		It(TEXT("refuses a Copy whose destination is the project root"), [this]
		{
			ExceptionHandler->CallWithinScriptContext([this]
			{
				VerseSourceEditorSubsystemPathResolutionTests::GetVerseSourceEditorSubsystem().Copy(VerseSourceEditorSubsystemPathResolutionTests::ToVirtualVersePath(TEXT("a.verse")), TEXT(""), false);
			});
			TestTrue(TEXT("Refused (raised)"), !ExceptionText().IsEmpty());
			TestTrue(TEXT("Source untouched"), ProjectFileExists(TEXT("a.verse")));
		});
	});
}

#endif
