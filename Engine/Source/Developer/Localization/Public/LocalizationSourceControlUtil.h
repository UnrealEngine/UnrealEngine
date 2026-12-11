// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once 

#include "Async/Mutex.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreMinimal.h"
#include "LocTextHelper.h"
#include "SourceControlOperations.h"
#include "Templates/SharedPointer.h"

#define UE_API LOCALIZATION_API

class FText;

/**
 * Revision control for a localization run: reads what it needs (eg, which files changed), checks out and tracks the files
 * the run writes, and submits or reverts them at the end.
 * The operations that change revision control are virtual, so FLocalizationReadOnlySCC can turn them into no-ops for a run
 * that must change nothing, such as a dry run, while the run still uses it as it would any FLocalizationSCC.
 */
class FLocalizationSCC
{
public:
	enum class EInitSCC
	{
		Never,
		Always,
		Commandlet,
	};

	UE_API explicit FLocalizationSCC(const EInitSCC InitSCC = EInitSCC::Commandlet);
	UE_API virtual ~FLocalizationSCC();

	/** Create a FLocalizationSCC, but only if a SCC provider is enabled */
	static UE_API TSharedPtr<FLocalizationSCC> CreateIfSCCEnabled(const EInitSCC InitSCC);

	/** Start a block of parallel tasks (may be nested); this will defer check-out requests until the final EndParallelTasks is called */
	UE_API void BeginParallelTasks();
	/** Stop a block of parallel tasks; this will attempt to perform any check-outs deferred during the block */
	UE_API bool EndParallelTasks(FText& OutError);

	/** Attempt to check-out the given file; if called during a parallel tasks block, the file will be made writable and the check-out request deferred */
	UE_API virtual bool CheckOutFile(const FString& InFile, FText& OutError);
	/** Record files already opened elsewhere so a later CheckinFiles covers them. For a caller that opened a large
	 * set in one batched operation: a run opens thousands of .po files, and a round trip each would cost more than
	 * the run. The files must already be open; this only adds them to the set. */
	UE_API virtual void TrackCheckedOutFiles(const TArray<FString>& InFiles);

	/** How many files are tracked as checked-out. CheckinFiles succeeds when there is nothing to check in, which is
	 * correct but indistinguishable from having checked something in. */
	UE_API int32 GetNumCheckedOutFiles() const;

	/** Whether this wrapper opened the file, or was told it had (see TrackCheckedOutFiles), as opposed to finding it
	 * open: a file open in the workspace that it does not track belongs to whoever opened it. */
	UE_API bool IsTrackedFile(const FString& InFile) const;

	/** Files this wrapper must never track: checking one out succeeds without tracking it, so it is neither submitted nor
	 * reverted by this wrapper. For files already open in the workspace before its owner started, which are someone
	 * else's change. */
	UE_API void SetFilesNotToTrack(const TArray<FString>& InFiles);

	/** Attempt to check-in every file that is currently tracked as checked-out; this cannot be called during a parallel tasks block */
	UE_API bool CheckinFiles(const FText& InChangeDescription, FText& OutError);
	/** As above, and gives in OutNumCheckedIn how many files were submitted: unchanged files are reverted first, so this
	 * is 0 when everything tracked turned out unchanged, which succeeds without submitting anything. */
	UE_API virtual bool CheckinFiles(const FText& InChangeDescription, FText& OutError, int32& OutNumCheckedIn);
	/** Reverts the tracked files that turned out unchanged and stops tracking them, leaving the rest open: what CheckinFiles
	 * does first, for a caller that does not submit. This cannot be called during a parallel tasks block. */
	UE_API virtual bool RevertUnchangedFiles(FText& OutError);
	/** Attempt to revert every file that is currently tracked as checked-out; this cannot be called during a parallel tasks block */
	UE_API virtual bool CleanUp(FText& OutError);
	/** Attempt to revert the given file; this cannot be called during a parallel tasks block */
	UE_API virtual bool RevertFile(const FString& InFile, FText& OutError);
	/** Check whether SCC is ready to be used; this cannot be called during a parallel tasks block */
	UE_API bool IsReady(FText& OutError) const;

	/**
	 * Attempt to compare two revisions (opaque strings, eg, Perforce changelist numbers) to know whether the first one is newer than the other one.
	 * @return True if the comparison succeeded, or false if it failed (eg, a revision isn't valid, or the SCC provider doesn't support comparing revisions).
	 */
	UE_API bool IsRevisionNewer(const FString& InRevision, const FString& InOtherRevision, bool& bOutIsNewer, FText& OutError) const;

	/**
	 * Attempt to list the files that changed from a base revision to a target revision (opaque strings, eg, Perforce changelist numbers).
	 * Only the given files and directories (ending with a '/') are considered, or the whole workspace if none are given.
	 * @return True if the files were listed, or false if it failed (eg, a revision isn't valid, the base revision isn't older than the target
	 *         revision, or the SCC provider doesn't support listing changed files).
	 */
	UE_API bool GetChangedFiles(const FString& InBaseRevision, const FString& InTargetRevision, const TArray<FString>& InFiles, TArray<FGetChangedFiles::FChangedFile>& OutChangedFiles, FText& OutError) const;

	/**
	 * Lets this be used from another thread while the game thread keeps ticking: whatever has to be done on the game
	 * thread is passed to the dispatcher, which runs it there and returns once it has. Without one, as by default, those
	 * calls must be made on the game thread. Set and cleared on the game thread, while nothing else is using this.
	 */
	UE_API void SetGameThreadDispatcher(TFunction<void(TFunctionRef<void()>)> InDispatcher);

private:
	/** Whether this call has to go through the dispatcher: off the game thread with one set. */
	bool ShouldDispatchToGameThread() const;

	/** Reverts the unchanged tracked files and keeps tracking only those still open. Game thread, provider ready. */
	void RevertUnchangedTrackedFiles();

	TFunction<void(TFunctionRef<void()>)> GameThreadDispatcher;

	/** Set of files that were checked-out from SCC via CheckOutFile */
	TSet<FString> CheckedOutFiles;
	TSet<FString> FilesNotToTrack;
	/** Set of files that will be checked-out from SCC via CheckOutFile, but had to be deferred due to running in parallel mode */
	TSet<FString> DeferredCheckedOutFiles;
	/** Mutex protecting CheckedOutFiles and DeferredCheckedOutFiles when ParallelTasksCount > 0 */
	mutable UE::FMutex FilesMutex;
	/** >0 if this we're being used from a parallel tasks block, and need to defer check-out requests */
	std::atomic<uint16> ParallelTasksCount = 0;
	/** True if we called Init on the SCC during construction, and need to call Close during destruction */
	bool bDidInitSCC = false;
};

/**
 * A FLocalizationSCC that only reads revision control: everything that would change it (checking out, tracking, submitting or
 * reverting files) succeeds without doing anything, so it tracks no file. For a run that must change nothing, such as a dry
 * run, which may still need to read revision control (eg, an incremental gather listing the files that changed).
 * Parallel tasks blocks work as in FLocalizationSCC, so revision control still can't be read during one (nothing is deferred
 * in them, as nothing is checked out).
 * Note: It still initializes the revision control provider when constructed (see EInitSCC) and closes it when destroyed.
 */
class FLocalizationReadOnlySCC : public FLocalizationSCC
{
public:
	UE_API explicit FLocalizationReadOnlySCC(const EInitSCC InitSCC = EInitSCC::Commandlet);

	using FLocalizationSCC::CheckinFiles;

	//~ FLocalizationSCC interface
	UE_API virtual bool CheckOutFile(const FString& InFile, FText& OutError) override;
	UE_API virtual void TrackCheckedOutFiles(const TArray<FString>& InFiles) override;
	UE_API virtual bool CheckinFiles(const FText& InChangeDescription, FText& OutError, int32& OutNumCheckedIn) override;
	UE_API virtual bool RevertUnchangedFiles(FText& OutError) override;
	UE_API virtual bool CleanUp(FText& OutError) override;
	UE_API virtual bool RevertFile(const FString& InFile, FText& OutError) override;
};

class FLocFileSCCNotifies : public ILocFileNotifies
{
public:
	FLocFileSCCNotifies(const TSharedPtr<FLocalizationSCC>& InSourceControlInfo)
		: SourceControlInfo(InSourceControlInfo)
	{
	}

	/** Virtual destructor */
	virtual ~FLocFileSCCNotifies() = default;

	//~ ILocFileNotifies interface
	UE_API virtual void BeginParallelTasks() override;
	UE_API virtual void EndParallelTasks() override;
	virtual void PreFileRead(const FString& InFilename) override {}
	virtual void PostFileRead(const FString& InFilename) override {}
	UE_API virtual void PreFileWrite(const FString& InFilename) override;
	UE_API virtual void PostFileWrite(const FString& InFilename) override;

private:
	TSharedPtr<FLocalizationSCC> SourceControlInfo;
};

#undef UE_API
