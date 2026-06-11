// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Misc/ITransactionObjectAnnotation.h"
#include "Misc/Optional.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

class UEntityPrefab;

/**
 * Transaction annotation that captures TEDS-backed verse access state for a prefab.
 * The standard UObject transaction serializer cannot see TEDS columns or grant relations;
 * this annotation captures that state when a transaction opens and restores it on undo/redo.
 */
class FAccessSpecifierAnnotation : public ITransactionObjectAnnotation
{
public:
	FAccessSpecifierAnnotation() = default;
	explicit FAccessSpecifierAnnotation(const UEntityPrefab& Prefab);

	// FSnapshot holds only FString arrays, enums, and bools; no UObject refs to register.
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual void Serialize(FArchive& Ar) override;

	void Restore(const UEntityPrefab& Prefab) const;

private:
	// Snapshot of the prefab's TEDS-backed verse access state at the moment a transaction opens.
	// The UPROPERTY mirror fields on UEntityPrefab (ReadAccess, ConstructAccess) are written at
	// save time and are reverted by the standard UObject transaction serializer; this annotation
	// only covers the live TEDS state. bHadReadCol / bHadConstructCol distinguish "column absent"
	// from "column present with value Unspecified" so Restore can put the row back into the exact
	// shape it had pre-edit (the column-present/absent distinction matters: UI gating predicates
	// like RowHasConstructorAccess query HasColumns<>, so materializing a column where none was
	// would observably shift UI state across undo).
	struct FSnapshot
	{
		FString PrefabVersePath;
		TOptional<EVerseAccessLevel> ReadAccess;
		TOptional<EVerseAccessLevel> ConstructAccess;
		TArray<FString> ReadGrantVersePaths;
		TArray<FString> ConstructGrantVersePaths;
		bool bHadReadCol = false;
		bool bHadConstructCol = false;
		bool bAuthored = false;
		bool bValid = false;
	};

	FSnapshot Snapshot;
};

#endif // WITH_EDITOR
