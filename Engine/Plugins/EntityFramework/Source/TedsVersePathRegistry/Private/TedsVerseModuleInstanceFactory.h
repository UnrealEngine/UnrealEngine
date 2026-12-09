// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Delegates/IDelegateInstance.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"

#include "TedsVerseModuleInstanceFactory.generated.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::VerseModuleInstances
{
	/** Reconciles the asset tag and pending relation for a module-instance value row. */
	void ReconcileAsset(ICoreProvider& Storage, RowHandle Row, UObject& Instance);
}

/**
 * Mirrors Verse module-level instances into TEDS.
 *
 * A module-level constant is materialized as a default subobject on the CDO of the UVerseClass generated for its enclosing module. 
 * UTedsVersePathRegistryFactory already mirrors the *declaration* of such a constant as a Data kind Verse path row, but nothing links that row 
 * to the live UObject.
 *
 * This factory supplies the missing half, keeping the same split the Verse entity fields system uses: the object
 * gets its own ICompatibilityProvider value row and the declaration row stays purely declarative, with the two
 * joined by VerseFieldValueOf (Subject = value row, Object = declaration row). 
 *
 * Runs on every VPR sync because a Verse recompile replaces the generated types wholesale, so the instance objects
 * behind a surviving declaration row are new even though the declaration row handle is stable.
 */
UCLASS()
class UTedsVerseModuleInstanceFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	using ICoreProvider = UE::Editor::DataStorage::ICoreProvider;
	using RowHandle = UE::Editor::DataStorage::RowHandle;
	using QueryHandle = UE::Editor::DataStorage::QueryHandle;
	using RelationTypeHandle = UE::Editor::DataStorage::RelationTypeHandle;

	UTedsVerseModuleInstanceFactory();
	virtual ~UTedsVerseModuleInstanceFactory() override;

	/**
	 * Ordered after UTedsVersePathRegistryFactory (the default 127) so that by the time PostRegister runs here the
	 * registry factory has already published OnVersePathRowsSynced.
	 */
	virtual uint8 GetOrder() const override { return 128; }

	//~ Begin UEditorDataStorageFactory
	virtual void RegisterQueries(ICoreProvider& DataStorage) override;
	virtual void PostRegister(ICoreProvider& DataStorage) override;
	virtual void PreShutdown(ICoreProvider& DataStorage) override;
	//~ End UEditorDataStorageFactory

private:
	/**
	 * Walks every live Verse module class, registers each module-level instance with TEDS compatibility, and adds
	 * a FVerseModuleInstancePendingLinkColumn naming the declaration row for the link processor to consume.
	 */
	void ReconcileModuleInstances(ICoreProvider& Storage);

	/** Retires rows tagged FVerseModuleInstanceTag whose instance no longer exists. */
	void SweepStaleModuleInstances(ICoreProvider& Storage, const TSet<RowHandle>& LiveRows);

	ICoreProvider* DataStorage = nullptr;

	// Subscription to UTedsVersePathRegistryFactory::OnVersePathRowsSynced.
	FDelegateHandle RowsSyncedHandle;

	// Wires the pending-link column into a VerseFieldValueOf relation.
	QueryHandle LinkQuery = UE::Editor::DataStorage::InvalidQueryHandle;

	// Enumerates existing module-instance rows for the stale sweep.
	QueryHandle ModuleInstanceRowsQuery = UE::Editor::DataStorage::InvalidQueryHandle;

	// Resolved in PostRegister, once every factory has registered its relations.
	RelationTypeHandle ValueOfRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
};
