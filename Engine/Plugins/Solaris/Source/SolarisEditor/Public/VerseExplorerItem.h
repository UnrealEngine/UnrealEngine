// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

/** Type of item in the Verse Explorer tree */
enum class EVerseExplorerItemType : uint8
{
	ProjectRoot,		// Top-level project node wrapping all content dirs
	Directory,
	ContentDirectory,	// A project content directory root
	VerseFile,			// .verse file
	ModuleFile,			// .vmodule file
};

/**
 * Lightweight tree node for the VerseExplorer v2.0 file tree.
 * Constructed from Asset Registry path data. No UObject overhead.
 */
struct FVerseExplorerItem : public TSharedFromThis<FVerseExplorerItem>
{
	/** Display name shown in the tree (leaf of the path, e.g., "MyFile.verse") */
	FString DisplayName;

	/** Identifier path used for tree state tracking (AR package path for content dirs, disk path for read-only dirs) */
	FName Path;

	/** Absolute filesystem path for SCC/OS operations */
	FString DiskPath;

	/** What kind of item this is */
	EVerseExplorerItemType ItemType = EVerseExplorerItemType::Directory;

	/** Verse module path for module directories (e.g., /fortnite.com/devices) */
	FString VersePath;

	/** Whether this item is outside all project content directories (no editing allowed) */
	bool bIsReadOnly = false;

	/** Whether this item is a content dir root or project root (prevents rename/delete) */
	bool bIsContentRoot = false;

	/** Child items (sorted: directories first, then alphabetical) */
	TArray<TSharedPtr<FVerseExplorerItem>> Children;

	/** Weak reference to parent for upward traversal */
	TWeakPtr<FVerseExplorerItem> Parent;

	/** Memoized HasVerseFileDescendant result: -1 = unknown, 0 = false, 1 = true */
	mutable int8 CachedHasVerseFileDescendant = -1;

	/** Returns true if this item represents a file (not a directory) */
	bool IsFile() const
	{
		return ItemType == EVerseExplorerItemType::VerseFile || ItemType == EVerseExplorerItemType::ModuleFile;
	}

	/** Returns true if this item represents a directory */
	bool IsDirectory() const
	{
		return ItemType == EVerseExplorerItemType::Directory
			|| ItemType == EVerseExplorerItemType::ContentDirectory
			|| ItemType == EVerseExplorerItemType::ProjectRoot;
	}

	/** Returns true if this directory recursively contains at least one .verse file */
	bool HasVerseFileDescendant() const
	{
		if (CachedHasVerseFileDescendant < 0)
		{
			bool bResult = false;
			for (const TSharedPtr<FVerseExplorerItem>& Child : Children)
			{
				if (Child->ItemType == EVerseExplorerItemType::VerseFile
					|| (Child->IsDirectory() && Child->HasVerseFileDescendant()))
				{
					bResult = true;
					break;
				}
			}
			CachedHasVerseFileDescendant = bResult ? 1 : 0;
		}
		return CachedHasVerseFileDescendant > 0;
	}

	/** Drop the memoized HasVerseFileDescendant result so the next query recomputes it */
	void InvalidateHasVerseFileDescendantCache()
	{
		CachedHasVerseFileDescendant = -1;
	}

	/** Find a child directory by display name, or nullptr if not found */
	TSharedPtr<FVerseExplorerItem> FindChildDirectory(const FString& Name) const
	{
		for (const TSharedPtr<FVerseExplorerItem>& Child : Children)
		{
			if (Child->IsDirectory() && Child->DisplayName == Name)
			{
				return Child;
			}
		}
		return nullptr;
	}

	/** Sort children: directories first, then alphabetical by display name */
	void SortChildren()
	{
		Children.Sort([](const TSharedPtr<FVerseExplorerItem>& A, const TSharedPtr<FVerseExplorerItem>& B)
		{
			const bool bAIsDir = A->IsDirectory();
			const bool bBIsDir = B->IsDirectory();
			if (bAIsDir != bBIsDir)
			{
				return bAIsDir; // directories first
			}
			return A->DisplayName.Compare(B->DisplayName, ESearchCase::IgnoreCase) < 0;
		});
	}
};
