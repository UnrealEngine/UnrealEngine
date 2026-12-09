// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Color.h"
#include "Misc/Optional.h"
#include "NasSHKScanner.h"
#include "Templates/SharedPointer.h"

class SWidget;
struct FNasScanEntry;

namespace UE::ShaderAudit
{
	enum class EShaderAuditBuildSource : uint8
	{
		NAS,
		Zen
	};

	/** Display text for one cell of a browser row. */
	struct FShaderAuditRowLabel
	{
		FText Text;
		FText ToolTip;
		TOptional<FLinearColor> Color;
		bool bSubdued = false;
	};

	/**
	 * Owns one build source's rows and in-flight work. Game thread only.
	 * The browser panel sends commands and draws the reported state; it never reads source-specific data.
	 * Events are broadcast on the game thread.
	 *
	 * Every source shares the local cache: cached builds are listed, loaded and cleared the same way, and
	 * downloads from any source land in the same cache layout.
	 */
	class FShaderAuditBuildBackend : public TSharedFromThis<FShaderAuditBuildBackend>
	{
	public:
		FShaderAuditBuildBackend();
		virtual ~FShaderAuditBuildBackend() = default;

		virtual EShaderAuditBuildSource GetSource() const = 0;

		/** Called once, right after the backend becomes the active source. */
		virtual void Start()
		{
			Refresh();
		}

		/** Start or restart discovery for this source. */
		virtual void Refresh()
		{
		}

		/** Drop all rows and invalidate in-flight callbacks. */
		virtual void Reset()
		{
		}

		/** The user expanded a group; the backend may enrich its rows. Gathers bytecode for rows that list SHK paths. */
		virtual void OnGroupExpanded(const FString& GroupKey)
		{
			StartBytecodeDiscovery(GroupKey);
		}

		/**
		 * The user clicked Load or Cache on one format of one group.
		 * A cached format is loaded into sessions. A remote format is copied into the local cache and not loaded; the group's cache is rescanned.
		 */
		virtual void Load(const FString& GroupKey, const FString& FormatKey);

		/** True if ClearCache can delete local files for this source. */
		virtual bool SupportsClearCache() const
		{
			return true;
		}

		/** True while a synchronous cache operation is active. */
		bool IsCacheOperationInProgress() const
		{
			return bCacheOperationInProgress;
		}

		/** True while no cache operation, progress window or source work (IsBusy) is active. */
		virtual bool CanClearCache() const;

		/** Delete locally cached files after confirmation. Empty GroupKey clears everything; empty FormatKey clears the whole group. */
		virtual void ClearCache(const FString& GroupKey, const FString& FormatKey);

		/** True if caching a remote format also copies its bytecode. */
		bool ShouldIncludeBytecode() const
		{
			return bIncludeBytecode;
		}

		/** True while a format row is being enriched. */
		virtual bool IsFormatPending(const FString& GroupKey, const FString& FormatKey) const;

		/**
		 * Load runs only when this is true. Any progress window pumps Slate, so loads wait for it.
		 * Remote rows also wait until AreRemoteRowsComplete, because their file list may still grow.
		 */
		virtual bool CanLoadFormat(const FString& GroupKey, const FString& FormatKey) const;

		/** True while this format is being loaded. */
		virtual bool IsFormatLoading(const FString& GroupKey, const FString& FormatKey) const
		{
			return false;
		}

		/** True while this format is waiting in the source's load queue. */
		virtual bool IsFormatQueued(const FString& GroupKey, const FString& FormatKey) const
		{
			return false;
		}

		/** True when this format's load can be canceled. */
		virtual bool CanCancelFormat(const FString& GroupKey, const FString& FormatKey) const
		{
			return false;
		}

		/** Cancel this format's active load when supported. */
		virtual void CancelFormat(const FString& GroupKey, const FString& FormatKey)
		{
		}

		/** Return determinate progress for this format's active load, if available. */
		virtual TOptional<float> GetFormatProgress(const FString& GroupKey, const FString& FormatKey) const
		{
			return TOptional<float>();
		}

		virtual FText GetStatusText() const
		{
			return FText::GetEmpty();
		}

		/** Source-specific configuration shown above the list. */
		virtual TSharedPtr<SWidget> MakeSettingsWidget()
		{
			return nullptr;
		}

		/**
		 * Branches offered by the branch filter.
		 * If CanShowAllBranches is true, the filter adds "(All)" and hides rows locally.
		 * Otherwise the backend lists one branch at a time and SelectBranch switches it.
		 */
		virtual TArray<FString> GetBranchOptions() const;

		virtual bool CanShowAllBranches() const
		{
			return true;
		}

		/** Branch to select when the current selection is not an option. Empty selects "(All)" or the first option. */
		virtual FString GetDefaultBranch() const
		{
			return FString();
		}

		virtual void SelectBranch(const FString& Branch)
		{
		}

		/** True if the group belongs to a branch picked in the branch filter. */
		virtual bool IsGroupInBranch(const FNasBuildGroup& Group, const FString& Branch) const
		{
			return Group.Branch == Branch;
		}

		virtual FShaderAuditRowLabel GetGroupBranchLabel(const FNasBuildGroup& Group) const;
		virtual FShaderAuditRowLabel GetGroupFormatsLabel(const FNasBuildGroup& Group) const;
		virtual FShaderAuditRowLabel GetGroupStatusLabel(const FNasBuildGroup& Group) const;
		virtual FShaderAuditRowLabel GetFormatStatusLabel(const FNasBuildGroup& Group, const FString& FormatKey) const;

		/** Rows or status changed. */
		FSimpleMulticastDelegate& OnChanged()
		{
			return ChangedEvent;
		}

		/** New sessions were appended to FShaderAuditSession::GetSessions(). */
		FSimpleMulticastDelegate& OnSessionsLoaded()
		{
			return SessionsLoadedEvent;
		}

		/** True while this source has work the user can cancel. */
		virtual bool IsBusy() const = 0;

		/**
		 * True when remote rows list all of their files. Caching and bytecode discovery of remote rows wait for it,
		 * because a Gather freezes the row's file list.
		 */
		virtual bool AreRemoteRowsComplete() const
		{
			return !IsBusy();
		}

		/** True while any work is in flight, including automatic work that Cancel does not stop. */
		virtual bool HasWorkInFlight() const
		{
			return IsBusy() || bLocalScanInFlight || IsGatherInFlight() || bCacheOperationInProgress;
		}

		/** Stop in-flight work. Completed rows stay valid. Late callbacks must be rejected by their owners. */
		virtual void Cancel() = 0;

		/** Determinate progress in [0, 1] when known. */
		virtual TOptional<float> GetProgress() const
		{
			return TOptional<float>();
		}

		TMap<FString, TSharedPtr<FNasBuildGroup>>& GetGroups()
		{
			return Groups;
		}

		const TMap<FString, TSharedPtr<FNasBuildGroup>>& GetGroups() const
		{
			return Groups;
		}

		TSet<FString>& GetExpandedGroups()
		{
			return ExpandedGroups;
		}

		const TSet<FString>& GetExpandedGroups() const
		{
			return ExpandedGroups;
		}

	protected:
		virtual FText GetSourceDisplayName() const = 0;

		/** Rescan the local cache and merge cached rows into the groups. Other rows stay. */
		void ScanLocalCache();

		/** Drop cached rows, and groups left empty unless ShouldKeepEmptyGroup, then rescan. Empty GroupKey refreshes every group. */
		void RefreshLocalCache(const FString& GroupKey = FString());

		/** True for groups whose rows come from elsewhere, such as Zen builds that list formats only when expanded. */
		virtual bool ShouldKeepEmptyGroup(const FString& GroupKey) const
		{
			return false;
		}

		/** Invalidate local scans and Gather results. Call when all rows are dropped. */
		void ResetLocalCache();

		bool IsLocalScanInFlight() const
		{
			return bLocalScanInFlight;
		}

		bool IsGatherInFlight() const;

		/** Add new groups and formats, and refresh scanner rows that no Gather has touched. */
		void MergeScanResult(const FNasScanResult& Result);
		void AppendNasScanEntry(const FNasScanEntry& ScanEntry);
		/** Drop all NAS rows, including gathered ones, so a new scan lists them again. Expansion state is kept. */
		void RemoveNasFormats();

		/**
		 * Gather bytecode for every format row of the expanded group that lists SHK paths and has no bytecode yet,
		 * including rows ResolveBestFormats hides: it compares the cached and remote bytecode sizes.
		 * Remote rows need a BuildRoot; cached rows find their bytecode next to the SHKs.
		 */
		void StartBytecodeDiscovery(const FString& GroupKey);

		const FString& GetBuildRoot() const
		{
			return BuildRoot;
		}

		TSharedRef<SWidget> MakeLocalCacheSettingsRow();

		static FString MakeFormatStateKey(const FString& GroupKey, const FString& FormatKey)
		{
			return GroupKey + TEXT("::") + FormatKey;
		}

		void BroadcastChanged()
		{
			ChangedEvent.Broadcast();
		}

		void BroadcastSessionsLoaded()
		{
			SessionsLoadedEvent.Broadcast();
		}

	private:
		void OnLocalScanComplete(FNasScanResult&& Result);
		bool TryMergeInventory(const FString& GroupKey, const FString& FormatKey, FSessionFileInventory&& Inventory, int32 Generation);
		bool ConfirmClear(const FText& Message) const;
		bool IsCacheSettingsEditable() const;
		void SetCacheDir(const FString& InCacheDir);
		void SetIncludeBytecode(bool bInIncludeBytecode);
		void SaveCachePreferences() const;

	protected:
		FString CacheDir;
		bool bIncludeBytecode = true;
		/** Set when the last remote Cache failed or was canceled; cleared by the next successful one. */
		FString CacheError;
		/** Cache writes that outlived their backend, such as a Zen publish after a source switch. Game thread only. */
		static int32 NumDetachedCacheWrites;

	private:
		FString BuildRoot;
		/**
		 * Per-inventory Gather state, keyed by MakeFormatStateKey.
		 *   absent = scanner data; -N = Gather N in flight; +N = Gather N merged.
		 * A Gather result merges only while its row still holds -N, so removing the entry invalidates it.
		 */
		TMap<FString, int32> FormatStates;
		int32 LastGatherGeneration = 0;
		/** Bumped on each local scan and on reset. Older scan callbacks are dropped. */
		uint32 LocalScanGeneration = 0;
		bool bLocalScanInFlight = false;
		bool bCacheOperationInProgress = false;

		TMap<FString, TSharedPtr<FNasBuildGroup>> Groups;
		TSet<FString> ExpandedGroups;
		FSimpleMulticastDelegate ChangedEvent;
		FSimpleMulticastDelegate SessionsLoadedEvent;
	};

	TSharedRef<FShaderAuditBuildBackend> MakeBuildBackend(EShaderAuditBuildSource Source);

	/** Calls OnDone on the game thread with whether Source can be selected. NAS is always available. */
	void QueryBuildSourceAvailability(EShaderAuditBuildSource Source, TUniqueFunction<void(bool bAvailable)>&& OnDone);
}
