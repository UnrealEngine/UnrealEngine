// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/AutomationTest.h"
#include "IDirectoryWatcher.h"
#include "DirectoryWatcherModule.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY_STATIC(LogDirectoryWatcherTests, Log, All);

struct FDirectoryWatcherTestPayload
{
	FDelegateHandle WatcherDelegate;
	FString WorkingDir;
	TMap<FString, FFileChangeData::EFileChangeAction> ReportedChanges;

	/** Whether the registration call returned true; set before the constructor returns, even when registering off the game thread */
	bool bRegistrationSucceeded = false;

	FDirectoryWatcherTestPayload(const FString& InWorkingDir, uint32 Flags = 0, bool bRegisterOffGameThread = false)
		: WorkingDir(InWorkingDir)
	{
		IFileManager::Get().MakeDirectory(*WorkingDir, true);

		FDirectoryWatcherModule& Module = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher"));
		if (IDirectoryWatcher* DirectoryWatcher = Module.Get())
		{
			auto Callback = IDirectoryWatcher::FDirectoryChanged::CreateRaw(this, &FDirectoryWatcherTestPayload::OnDirectoryChanged);
			if (bRegisterOffGameThread)
			{
				// A dedicated thread rather than a task, because waiting on a task from the game thread can run it inline
				Async(EAsyncExecution::Thread, [this, DirectoryWatcher, Callback, Flags]()
				{
					check(!IsInGameThread());
					bRegistrationSucceeded = DirectoryWatcher->RegisterDirectoryChangedCallback_Handle(WorkingDir, Callback, WatcherDelegate, Flags);
				}).Wait();
			}
			else
			{
				bRegistrationSucceeded = DirectoryWatcher->RegisterDirectoryChangedCallback_Handle(WorkingDir, Callback, WatcherDelegate, Flags);
			}
		}
	}
	~FDirectoryWatcherTestPayload()
	{
		FDirectoryWatcherModule& Module = FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher"));
		if (IDirectoryWatcher* DirectoryWatcher = Module.Get())
		{
			DirectoryWatcher->UnregisterDirectoryChangedCallback_Handle(WorkingDir, WatcherDelegate);
		}

		IFileManager::Get().DeleteDirectory(*WorkingDir, false, true);
	}

	void OnDirectoryChanged(const TArray<FFileChangeData>& InFileChanges)
	{
		for (const auto& Change : InFileChanges)
		{
			FString RelativeFilename = *FPaths::ConvertRelativePathToFull(Change.Filename) + FPaths::ConvertRelativePathToFull(WorkingDir).Len();

			UE_LOGF(LogDirectoryWatcherTests, Log, "File '%ls'. Code: %d.", *Change.Filename, (uint8)Change.Action);

			FFileChangeData::EFileChangeAction* Existing = ReportedChanges.Find(RelativeFilename);
			if (Existing)
			{
				switch (Change.Action)
				{
				case FFileChangeData::FCA_Added:
					*Existing = FFileChangeData::FCA_Modified;
					break;

				case FFileChangeData::FCA_Modified:
					// We ignore these since added + modified == added, and removed + modified = removed.
					break;

				case FFileChangeData::FCA_Removed:
					*Existing = FFileChangeData::FCA_Removed;
					break;
				}
			}
			else
			{
				ReportedChanges.Add(RelativeFilename, Change.Action);
			}
		}
	}
};

namespace DirectoryWatcherTests
{
	FString GetWorkingDirAsRelativePath()
	{
		return FPaths::AutomationTransientDir() / TEXT("DirectoryWatcher") / TEXT("");
	}

	FString GetWorkingDir()
	{
		return FPaths::ConvertRelativePathToFull(GetWorkingDirAsRelativePath()) / TEXT("");
	}
}

static const float TestTickDelay = 1.0f;
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherSimpleCreateTest, "System.Plugins.Directory Watcher.Simple Create", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherSimpleCreateTest::RunTest(const FString& Parameters)
{
	const FString WorkingDir = DirectoryWatcherTests::GetWorkingDir();

	static const TCHAR* Filename = TEXT("created.tmp");

	// Start watching the directory
	TSharedPtr<FDirectoryWatcherTestPayload> Test = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDir));

	// Give the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir, Test]{

		// Create a file and check that it got reported as created
		FFileHelper::SaveStringToFile(TEXT(""), *(WorkingDir / Filename));

		AddCommand(new FDelayedFunctionLatentCommand([this, Test]{

			FFileChangeData::EFileChangeAction* Action = Test->ReportedChanges.Find(Filename);

			if (!Action || *Action != FFileChangeData::FCA_Added)
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "New file '%ls' was not correctly reported as being added.", Filename);
			}

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherSimpleModifyTest, "System.Plugins.Directory Watcher.Simple Modify", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherSimpleModifyTest::RunTest(const FString& Parameters)
{
	const FString WorkingDir = DirectoryWatcherTests::GetWorkingDir();

	static const TCHAR* Filename = TEXT("modified.tmp");

	// Create a file first
	FFileHelper::SaveStringToFile(TEXT(""), *(WorkingDir / Filename));

	AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir]{

		// Start watching the directory
		TSharedPtr<FDirectoryWatcherTestPayload> Test = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDir));

		AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir, Test]{

			// Manipulate the file
			FFileHelper::SaveStringToFile(TEXT("Some content"), *(WorkingDir / Filename));

			AddCommand(new FDelayedFunctionLatentCommand([this, Test]{

				FFileChangeData::EFileChangeAction* Action = Test->ReportedChanges.Find(Filename);

				if (!Action || *Action != FFileChangeData::FCA_Modified)
				{
					UE_LOGF(LogDirectoryWatcherTests, Error, "File '%ls' was not correctly reported as being modified.", Filename);
				}

			}, TestTickDelay));

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherSimpleDeleteTest, "System.Plugins.Directory Watcher.Simple Delete", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherSimpleDeleteTest::RunTest(const FString& Parameters)
{
	const FString WorkingDir = DirectoryWatcherTests::GetWorkingDir();

	static const TCHAR* Filename = TEXT("removed.tmp");

	// Create a file first
	FFileHelper::SaveStringToFile(TEXT(""), *(WorkingDir / Filename));

	// Start watching the directory
	TSharedPtr<FDirectoryWatcherTestPayload> Test = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDir));

	// Give the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir, Test]{

		// Delete the file
		IFileManager::Get().Delete(*(WorkingDir / Filename));

		AddCommand(new FDelayedFunctionLatentCommand([this, Test]{

			FFileChangeData::EFileChangeAction* Action = Test->ReportedChanges.Find(Filename);

			if (!Action || *Action != FFileChangeData::FCA_Removed)
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "File '%ls' was not correctly reported as being deleted.", Filename);
			}

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherSubFolderTest, "System.Plugins.Directory Watcher.Sub Folder", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherSubFolderTest::RunTest(const FString& Parameters)
{
	const FString WorkingDir = DirectoryWatcherTests::GetWorkingDir();

	static const TCHAR* CreatedFilename = TEXT("sub_folder/created.tmp");
	static const TCHAR* ModifiedFilename = TEXT("sub_folder/modified.tmp");
	static const TCHAR* RemovedFilename = TEXT("sub_folder/removed.tmp");

	// Delete the created file, and create the modified and file to be deleted.
	IFileManager::Get().Delete(*( WorkingDir / CreatedFilename ));
	FFileHelper::SaveStringToFile(TEXT(""), *(WorkingDir / ModifiedFilename));
	FFileHelper::SaveStringToFile(TEXT(""), *(WorkingDir / RemovedFilename));

	// Give the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir]{

		// Start watching the directory
		TSharedPtr<FDirectoryWatcherTestPayload> Test = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDir));

		// Give the stream time to start up before doing the test
		AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir, Test]{

			// Create a new file
			FFileHelper::SaveStringToFile(TEXT(""), *(WorkingDir / CreatedFilename));
			// Modify another file
			FFileHelper::SaveStringToFile(TEXT("Some content"), *(WorkingDir / ModifiedFilename));
			// Delete a file
			IFileManager::Get().Delete(*(WorkingDir / RemovedFilename));

			AddCommand(new FDelayedFunctionLatentCommand([this, Test]{

				FFileChangeData::EFileChangeAction* Action = Test->ReportedChanges.Find(CreatedFilename);
				if (!Action || *Action != FFileChangeData::FCA_Added)
				{
					UE_LOGF(LogDirectoryWatcherTests, Error, "File '%ls' was not correctly reported as being added.", CreatedFilename);
				}

				Action = Test->ReportedChanges.Find(ModifiedFilename);
				if (!Action || *Action != FFileChangeData::FCA_Modified)
				{
					UE_LOGF(LogDirectoryWatcherTests, Error, "File '%ls' was not correctly reported as being modified.", ModifiedFilename);
				}

				Action = Test->ReportedChanges.Find(RemovedFilename);
				if (!Action || *Action != FFileChangeData::FCA_Removed)
				{
					UE_LOGF(LogDirectoryWatcherTests, Error, "File '%ls' was not correctly reported as being deleted.", RemovedFilename);
				}

			}, TestTickDelay));

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherNewFolderTest, "System.Plugins.Directory Watcher.New Folder", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherNewFolderTest::RunTest(const FString& Parameters)
{
	const FString WorkingDir = DirectoryWatcherTests::GetWorkingDir();

	static const TCHAR* CreatedDirectory = TEXT("created");
	static const TCHAR* RemovedDirectory = TEXT("removed");

	IFileManager::Get().DeleteDirectory(*( WorkingDir / CreatedDirectory ), true);

	// Give the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir] {

		IFileManager::Get().MakeDirectory(*(WorkingDir / RemovedDirectory), true);

		// Start watching the directory
		TSharedPtr<FDirectoryWatcherTestPayload> Test = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDir, IDirectoryWatcher::WatchOptions::IncludeDirectoryChanges));

		// Give the stream time to start up before doing the test
		AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir, Test] {

			IFileManager::Get().MakeDirectory(*(WorkingDir / CreatedDirectory), true);
			IFileManager::Get().DeleteDirectory(*(WorkingDir / RemovedDirectory), true);

			AddCommand(new FDelayedFunctionLatentCommand([this, Test] {

				FFileChangeData::EFileChangeAction* Action = Test->ReportedChanges.Find(CreatedDirectory);
				if (!Action || *Action != FFileChangeData::FCA_Added)
				{
					UE_LOGF(LogDirectoryWatcherTests, Error, "Folder '%ls' was not correctly reported as being added.", CreatedDirectory);
				}

				Action = Test->ReportedChanges.Find(RemovedDirectory);
				if (!Action || *Action != FFileChangeData::FCA_Removed)
				{
					UE_LOGF(LogDirectoryWatcherTests, Error, "Folder '%ls' was not correctly reported as being removed.", RemovedDirectory);
				}

			}, TestTickDelay));

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherIgnoreSubtreeTest, "System.Plugins.Directory Watcher.Ignore Subtree", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherIgnoreSubtreeTest::RunTest(const FString& Parameters)
{
	const FString WorkingDir = DirectoryWatcherTests::GetWorkingDir();

	static const TCHAR* ChildDirectory = TEXT("child");
	static const TCHAR* GrandchildDirectory = TEXT("grandchild");

	IFileManager::Get().DeleteDirectory(*( WorkingDir / ChildDirectory ), true);

	// Give the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir]{

		// Start watching the directory
		TSharedPtr<FDirectoryWatcherTestPayload> Test = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDir, IDirectoryWatcher::WatchOptions::IgnoreChangesInSubtree | IDirectoryWatcher::WatchOptions::IncludeDirectoryChanges));

		// Give the stream time to start up before doing the test
		AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir, Test]{

			IFileManager::Get().MakeDirectory(*(WorkingDir / ChildDirectory), true);
			IFileManager::Get().MakeDirectory(*(WorkingDir / ChildDirectory / GrandchildDirectory), true);

			AddCommand(new FDelayedFunctionLatentCommand([this, Test]{

				FFileChangeData::EFileChangeAction* Action = Test->ReportedChanges.Find(ChildDirectory);
				if (!Action || *Action != FFileChangeData::FCA_Added)
				{
					UE_LOGF(LogDirectoryWatcherTests, Error, "Folder '%ls' was not correctly reported as being added.", ChildDirectory);
				}

				Action = Test->ReportedChanges.Find(GrandchildDirectory);
				if (Action)
				{
					UE_LOGF(LogDirectoryWatcherTests, Error, "Changes to folder '%ls' (creation of subfolder '%ls') was reported in spite of us setting the mode 'ignore changes in subtree'.",
						ChildDirectory, GrandchildDirectory);
				}

			}, TestTickDelay));

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}

// A recursive watch must see subtree changes even when the same directory is already watched with IgnoreChangesInSubtree.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherMixedSubtreeFlagsTest, "System.Plugins.Directory Watcher.Mixed Subtree Flags", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherMixedSubtreeFlagsTest::RunTest(const FString& Parameters)
{
	const FString WorkingDir = DirectoryWatcherTests::GetWorkingDir();

	static const TCHAR* ChildDirectory = TEXT("child");
	static const TCHAR* GrandchildFile = TEXT("child/grandchild.tmp");

	IFileManager::Get().DeleteDirectory(*(WorkingDir / ChildDirectory), false, true);
	IFileManager::Get().MakeDirectory(*(WorkingDir / ChildDirectory), true);

	// Give the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir]{

		TSharedPtr<FDirectoryWatcherTestPayload> ShallowTest = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDir, IDirectoryWatcher::WatchOptions::IgnoreChangesInSubtree));
		TSharedPtr<FDirectoryWatcherTestPayload> RecursiveTest = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDir));

		// Give the stream time to start up before doing the test
		AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir, ShallowTest, RecursiveTest]{

			FFileHelper::SaveStringToFile(TEXT(""), *(WorkingDir / GrandchildFile));

			AddCommand(new FDelayedFunctionLatentCommand([this, ShallowTest, RecursiveTest]{

				FFileChangeData::EFileChangeAction* Action = RecursiveTest->ReportedChanges.Find(GrandchildFile);
				if (!Action || *Action != FFileChangeData::FCA_Added)
				{
					UE_LOGF(LogDirectoryWatcherTests, Error, "New file '%ls' was not reported to the recursive watcher of a directory that also has a non-recursive watcher.", GrandchildFile);
				}

			}, TestTickDelay));

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}

// Test dual directory watchers for the same directory using both relative and absolute paths.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherCreateDualWatchersTest, "System.Plugins.Directory Watcher.Create Dual Watchers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherCreateDualWatchersTest::RunTest(const FString& Parameters)
{
	static const TCHAR* Filename = TEXT("dual.tmp");

	const FString WorkingDirRelativePath = DirectoryWatcherTests::GetWorkingDirAsRelativePath();
	const FString WorkingDirFullPath = DirectoryWatcherTests::GetWorkingDir();
	const FString FileFullPath = WorkingDirFullPath / Filename;

	// Start watching the directory using relative path
	TSharedPtr<FDirectoryWatcherTestPayload> WatchRelativePath = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDirRelativePath));

	// Start watching the directory using full path
	TSharedPtr<FDirectoryWatcherTestPayload> WatchFullPath = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDirFullPath));

	// Give the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, FileFullPath, WatchRelativePath, WatchFullPath] {

		// Create a file and check that it got reported as created by both watchers
		FFileHelper::SaveStringToFile(TEXT(""), *FileFullPath);

		AddCommand(new FDelayedFunctionLatentCommand([this, WatchRelativePath, WatchFullPath] {

			FFileChangeData::EFileChangeAction* Action = WatchRelativePath->ReportedChanges.Find(Filename);

			if (!Action || *Action != FFileChangeData::FCA_Added)
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "New file '%ls' was not correctly reported as being added by relative path watcher.", Filename);
			}

			Action = WatchFullPath->ReportedChanges.Find(Filename);

			if (!Action || *Action != FFileChangeData::FCA_Added)
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "New file '%ls' was not correctly reported as being added by full path watcher.", Filename);
			}

			}, TestTickDelay));

		}, TestTickDelay));

	return true;
}

// Registering off the game thread is deferred to the game thread; the handle must be usable immediately.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherRegisterOffGameThreadTest, "System.Plugins.Directory Watcher.Register Off Game Thread", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherRegisterOffGameThreadTest::RunTest(const FString& Parameters)
{
	const FString WorkingDir = DirectoryWatcherTests::GetWorkingDir();

	static const TCHAR* Filename = TEXT("offgamethread.tmp");

	TSharedPtr<FDirectoryWatcherTestPayload> Test = MakeShareable(new FDirectoryWatcherTestPayload(WorkingDir, 0, /*bRegisterOffGameThread*/ true));
	TestTrue(TEXT("Registration off the game thread returns true"), Test->bRegistrationSucceeded);
	TestTrue(TEXT("Registration off the game thread returns a valid handle"), Test->WatcherDelegate.IsValid());

	// Give the deferred registration and the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, WorkingDir, Test]{

		FFileHelper::SaveStringToFile(TEXT(""), *(WorkingDir / Filename));

		AddCommand(new FDelayedFunctionLatentCommand([this, Test]{

			FFileChangeData::EFileChangeAction* Action = Test->ReportedChanges.Find(Filename);

			if (!Action || *Action != FFileChangeData::FCA_Added)
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "New file '%ls' was not reported as being added to a directory watched from off the game thread.", Filename);
			}

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}

namespace DirectoryWatcherTests
{
	IDirectoryWatcher* GetDirectoryWatcher()
	{
		return FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")).Get();
	}

	/** Reports a change to a file in the given directory, either by writing the file or as an external change */
	void ReportFileChange(const FString& Directory, const TCHAR* Filename, bool bExternal)
	{
		if (bExternal)
		{
			const FFileChangeData FileChange(Directory / Filename, FFileChangeData::FCA_Added);
			FModuleManager::LoadModuleChecked<FDirectoryWatcherModule>(TEXT("DirectoryWatcher")).RegisterExternalChanges(MakeArrayView(&FileChange, 1));
		}
		else
		{
			FFileHelper::SaveStringToFile(TEXT(""), *(Directory / Filename));
		}
	}

	/** Two watches of one directory, each of which unregisters the other when it's invoked, so only one should ever be invoked */
	struct FMutualUnregisterPayload
	{
		FString WorkingDir;
		FDelegateHandle Handles[2];
		int32 NumInvocations[2] = { 0, 0 };

		/** The handle unregistered from within a callback, kept to check that the unregistration was applied */
		FDelegateHandle UnregisteredHandle;

		bool bUnregisterFromCallbackSucceeded = true;

		explicit FMutualUnregisterPayload(const FString& InWorkingDir)
			: WorkingDir(InWorkingDir)
		{
			IFileManager::Get().MakeDirectory(*WorkingDir, true);

			if (IDirectoryWatcher* DirectoryWatcher = GetDirectoryWatcher())
			{
				for (int32 Index = 0; Index < UE_ARRAY_COUNT(Handles); ++Index)
				{
					DirectoryWatcher->RegisterDirectoryChangedCallback_Handle(WorkingDir, IDirectoryWatcher::FDirectoryChanged::CreateRaw(this, &FMutualUnregisterPayload::OnDirectoryChanged, Index), Handles[Index]);
				}
			}
		}

		~FMutualUnregisterPayload()
		{
			if (IDirectoryWatcher* DirectoryWatcher = GetDirectoryWatcher())
			{
				for (const FDelegateHandle& Handle : Handles)
				{
					if (Handle.IsValid())
					{
						DirectoryWatcher->UnregisterDirectoryChangedCallback_Handle(WorkingDir, Handle);
					}
				}
			}

			IFileManager::Get().DeleteDirectory(*WorkingDir, false, true);
		}

		void OnDirectoryChanged(const TArray<FFileChangeData>& InFileChanges, int32 Index)
		{
			++NumInvocations[Index];

			FDelegateHandle& OtherHandle = Handles[1 - Index];
			if (OtherHandle.IsValid())
			{
				bUnregisterFromCallbackSucceeded &= GetDirectoryWatcher()->UnregisterDirectoryChangedCallback_Handle(WorkingDir, OtherHandle);
				UnregisteredHandle = OtherHandle;
				OtherHandle.Reset();
			}
		}

		void CheckResults(const TCHAR* ChangeDescription)
		{
			if (NumInvocations[0] == 0 && NumInvocations[1] == 0)
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "Neither watch was invoked for %ls.", ChangeDescription);
			}
			else if (NumInvocations[0] != 0 && NumInvocations[1] != 0)
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "A watch was invoked for %ls after being unregistered from within another watch's callback.", ChangeDescription);
			}

			if (!bUnregisterFromCallbackSucceeded)
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "Unregistering from within a callback for %ls returned false.", ChangeDescription);
			}

			// Outside of dispatch, so this is applied immediately, and fails if the earlier unregistration was applied
			if (UnregisteredHandle.IsValid() && GetDirectoryWatcher()->UnregisterDirectoryChangedCallback_Handle(WorkingDir, UnregisteredHandle))
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "Unregistering from within a callback for %ls was not applied after the callbacks were invoked.", ChangeDescription);
			}
		}
	};

	/** A watch whose delegate is unbound straight after registering, as if its object had been destroyed without unregistering */
	struct FDeadDelegatePayload
	{
		struct FReceiver
		{
			void OnDirectoryChanged(const TArray<FFileChangeData>& InFileChanges)
			{
			}
		};

		FString WorkingDir;
		FDelegateHandle Handle;
		bool bRegistrationSucceeded = false;

		explicit FDeadDelegatePayload(const FString& InWorkingDir)
			: WorkingDir(InWorkingDir)
		{
			IFileManager::Get().MakeDirectory(*WorkingDir, true);

			if (IDirectoryWatcher* DirectoryWatcher = GetDirectoryWatcher())
			{
				// The receiver is destroyed when this goes out of scope, which unbinds the delegate
				TSharedRef<FReceiver> Receiver = MakeShared<FReceiver>();
				bRegistrationSucceeded = DirectoryWatcher->RegisterDirectoryChangedCallback_Handle(WorkingDir, IDirectoryWatcher::FDirectoryChanged::CreateSP(Receiver, &FReceiver::OnDirectoryChanged), Handle);
			}
		}

		~FDeadDelegatePayload()
		{
			if (IDirectoryWatcher* DirectoryWatcher = GetDirectoryWatcher())
			{
				DirectoryWatcher->UnregisterDirectoryChangedCallback_Handle(WorkingDir, Handle);
			}

			IFileManager::Get().DeleteDirectory(*WorkingDir, false, true);
		}

		void CheckResults(const TCHAR* ChangeDescription)
		{
			if (!bRegistrationSucceeded)
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "Registering a watch to be left with an unbound delegate failed.");
			}
			// Fails if the registration was cleaned up when the change was reported
			else if (GetDirectoryWatcher()->UnregisterDirectoryChangedCallback_Handle(WorkingDir, Handle))
			{
				UE_LOGF(LogDirectoryWatcherTests, Error, "A watch with an unbound delegate was not removed when %ls was reported to it.", ChangeDescription);
			}
		}
	};
}

// Unregistering a watch from within another watch's callback must stop it being invoked straight away, and must be applied once the callbacks have been invoked.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherUnregisterDuringCallbackTest, "System.Plugins.Directory Watcher.Unregister During Callback", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherUnregisterDuringCallbackTest::RunTest(const FString& Parameters)
{
	const FString OSWorkingDir = DirectoryWatcherTests::GetWorkingDir() / TEXT("UnregisterDuringCallbackOS") / TEXT("");
	const FString ExternalWorkingDir = DirectoryWatcherTests::GetWorkingDir() / TEXT("UnregisterDuringCallbackExternal") / TEXT("");

	static const TCHAR* Filename = TEXT("unregister.tmp");

	// The OS watcher and the proxy's external changes are dispatched separately, so each is tested in its own directory
	TSharedPtr<DirectoryWatcherTests::FMutualUnregisterPayload> OSTest = MakeShared<DirectoryWatcherTests::FMutualUnregisterPayload>(OSWorkingDir);
	TSharedPtr<DirectoryWatcherTests::FMutualUnregisterPayload> ExternalTest = MakeShared<DirectoryWatcherTests::FMutualUnregisterPayload>(ExternalWorkingDir);

	// Give the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, OSWorkingDir, ExternalWorkingDir, OSTest, ExternalTest]{

		DirectoryWatcherTests::ReportFileChange(OSWorkingDir, Filename, /*bExternal*/ false);
		DirectoryWatcherTests::ReportFileChange(ExternalWorkingDir, Filename, /*bExternal*/ true);

		AddCommand(new FDelayedFunctionLatentCommand([this, OSTest, ExternalTest]{

			OSTest->CheckResults(TEXT("a change reported by the OS"));
			ExternalTest->CheckResults(TEXT("an external change"));

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}

// A watch whose delegate stops being bound without being unregistered must be removed the next time a change is reported to it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryWatcherDeadDelegateCleanupTest, "System.Plugins.Directory Watcher.Dead Delegate Cleanup", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FDirectoryWatcherDeadDelegateCleanupTest::RunTest(const FString& Parameters)
{
	const FString OSWorkingDir = DirectoryWatcherTests::GetWorkingDir() / TEXT("DeadDelegateOS") / TEXT("");
	const FString ExternalWorkingDir = DirectoryWatcherTests::GetWorkingDir() / TEXT("DeadDelegateExternal") / TEXT("");

	static const TCHAR* Filename = TEXT("deaddelegate.tmp");

	// The OS watcher and the proxy's external changes are dispatched separately, so each is tested in its own directory
	TSharedPtr<DirectoryWatcherTests::FDeadDelegatePayload> OSTest = MakeShared<DirectoryWatcherTests::FDeadDelegatePayload>(OSWorkingDir);
	TSharedPtr<DirectoryWatcherTests::FDeadDelegatePayload> ExternalTest = MakeShared<DirectoryWatcherTests::FDeadDelegatePayload>(ExternalWorkingDir);

	// Give the stream time to start up before doing the test
	AddCommand(new FDelayedFunctionLatentCommand([this, OSWorkingDir, ExternalWorkingDir, OSTest, ExternalTest]{

		DirectoryWatcherTests::ReportFileChange(OSWorkingDir, Filename, /*bExternal*/ false);
		DirectoryWatcherTests::ReportFileChange(ExternalWorkingDir, Filename, /*bExternal*/ true);

		AddCommand(new FDelayedFunctionLatentCommand([this, OSTest, ExternalTest]{

			OSTest->CheckResults(TEXT("a change reported by the OS"));
			ExternalTest->CheckResults(TEXT("an external change"));

		}, TestTickDelay));

	}, TestTickDelay));

	return true;
}
