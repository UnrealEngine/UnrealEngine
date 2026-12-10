// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

#include "Insights/TimingProfiler/Models/UserAnnotation.h"

namespace UE::Insights { class FTraceMetadataFile; }

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * In-memory store for user annotations, backed by an FTraceMetadataFile.
 * Serializes to the [Annotations] section of the .utrace.ini sidecar.
 * Each mutation auto-saves to disk and increments ChangeNumber.
 */
class FUserAnnotationStore
{
public:
	explicit FUserAnnotationStore(TSharedPtr<FTraceMetadataFile> InMetadataFile);

	void LoadFromMetadata();
	bool SaveToMetadata();

	bool AddAnnotation(const FUserAnnotation& Annotation);
	bool UpdateAnnotation(const FUserAnnotation& Annotation);
	bool RemoveAnnotation(const FGuid& Id);
	const FUserAnnotation* FindAnnotation(const FGuid& Id) const;

	/** Appends all annotations and saves once. Returns false (and reverts) if the save fails. */
	bool AddAnnotations(const TArray<FUserAnnotation>& ToAdd);
	/** Removes all matching annotations with a single save. Returns the count removed; fills OutRemoved with copies (for undo). */
	int32 RemoveAnnotations(const TArray<FGuid>& Ids, TArray<FUserAnnotation>* OutRemoved = nullptr);

	/** Records one user delete action (1 entry for a single delete, N for a bulk delete) so one undo restores it whole. */
	void RecordDeletion(TArray<FUserAnnotation> DeletedBatch);
	/** Returns true if there is at least one recorded deletion that can be undone. */
	bool CanUndoDeletion() const { return RecentlyDeleted.Num() > 0; }
	/** Re-adds the most recent deletion batch via AddAnnotations. Returns count restored; sets OutNumFailed if the re-add failed (read-only sidecar). */
	int32 UndoLastDeletion(int32* OutNumFailed = nullptr);

	void EnumerateAnnotations(double StartTime, double EndTime, TFunctionRef<void(const FUserAnnotation&)> Callback) const;

	const TArray<FUserAnnotation>& GetAllAnnotations() const { return Annotations; }
	uint64 GetChangeNumber() const { return ChangeNumber; }

	/** Runtime mirror of "show annotations" toggle. Owned by the extender; not persisted here. */
	bool AreAnnotationsVisible() const { return bAnnotationsVisible; }
	void SetAnnotationsVisible(bool bInVisible);

private:
	/** Rewrites the [Annotations] section in MetadataFile from the in-memory Annotations array. */
	void SyncSectionFromAnnotations();
	void WriteAnnotationToMetadata(int32 Index, const FUserAnnotation& Annotation);
	bool ReadAnnotationFromMetadata(int32 Index, FUserAnnotation& OutAnnotation);

	TSharedPtr<FTraceMetadataFile> MetadataFile;
	TArray<FUserAnnotation> Annotations;
	uint64 ChangeNumber = 0;
	bool bAnnotationsVisible = true;

	/** Stack of deleted-annotation batches for undo (newest last). Capped, session-scoped, not persisted. */
	TArray<TArray<FUserAnnotation>> RecentlyDeleted;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler
