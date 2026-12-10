// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Mass/EntityHandle.h"
#include "Mass/EntityQuery.h"
#include "Mass/Processor.h"
#include "MassCharacterAttachmentTypes.h"
#include "MassCharacterVisualizationHandler.h"
#include "MassSkinnedMeshRepresentationTypes.h"

#include "MassCharacterVisInitTestTypes.generated.h"

namespace UE::MassCharacters::Tests::VisInit
{
	/** What UMassCharacterBindVisualizationTestProcessor saw for one entity. */
	struct FBindTestRecord
	{
		EBindResult Result = EBindResult::Skipped;

		/** The entity's bound desc read back inside the same Execute. */
		FSkinnedMeshInstanceVisualizationDescHandle HandleAfterBind;
	};
}

/** Binds every visualized entity through UMassCharacterSubsystem::BindVisualization, as a game processor does, and records each result. */
UCLASS()
class UMassCharacterBindVisualizationTestProcessor : public UMassProcessor
{
	GENERATED_BODY()

public:
	UMassCharacterBindVisualizationTestProcessor();

	/** Null when Entity is missing from the last Execute. */
	const UE::MassCharacters::Tests::VisInit::FBindTestRecord* FindRecord(FMassEntityHandle Entity) const;

protected:
	virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override;
	virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override;

private:
	FMassEntityQuery EntityQuery;
	TMap<FMassEntityHandle, UE::MassCharacters::Tests::VisInit::FBindTestRecord> Records;
};

/** Supplies a prepared runtime description with explicitly controlled completion. */
UCLASS()
class UMassCharacterRuntimeDescriptionTestHandler : public UMassCharacterVisualizationHandler
{
	GENERATED_BODY()

public:
	virtual FSkinnedMeshInstanceVisualizationDescHandle ResolveVisualizationDesc(
		TNotNull<UWorld*> World, const UObject* KeyData, EMassCharacterVisualizationStatus& OutStatus) const override;

	UPROPERTY()
	FSkinnedMeshInstanceVisualizationDesc Description;

	bool bPending = true;
};
