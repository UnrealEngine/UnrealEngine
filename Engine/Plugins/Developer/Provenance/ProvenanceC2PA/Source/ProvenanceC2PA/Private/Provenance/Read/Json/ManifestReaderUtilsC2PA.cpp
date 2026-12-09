// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Read/Json/ManifestReaderUtilsC2PA.h"

#if WITH_C2PA

#include "C2pa/KeyConstantsC2PA.h"
#include "C2pa/Store/WorkingStoreJsonUtils.h"
#include "Containers/UnrealString.h"
#include "Dom/JsonObject.h"
#include "LogProvenanceC2PA.h"
#include "Provenance/Actions/ActionMetaDataC2PA.h"
#include "Provenance/Ingredients/IngredientMetaDataC2PA.h"

namespace UE::ProvenanceC2PA::ManifestReaderUtils
{
TArray<TSharedPtr<FJsonObject>> FindNamedIngredients(
	const TSharedPtr<FJsonObject>& InManifest,
	const TSharedPtr<FJsonObject>& InAction,
	TFunctionRef<bool(const FJsonObject&)> InKeep)
{
	if (!InManifest || !InAction)
	{
		return {};
	}

	TArray<TSharedPtr<FJsonObject>> Ingredients;
	for (const FString& AssertionLabel : ActionMetaData::ReadIngredientAssertionLabels(*InAction))
	{
		const TSharedPtr<FJsonObject> Ingredient = IngredientMetaData::FindIngredientByAssertionLabel(*InManifest, AssertionLabel);
		if (!Ingredient)
		{
			UE_LOGF(LogProvenanceC2PA, Warning, "An action names '%ls' as an ingredient, which this manifest does not hold.", *AssertionLabel);
			continue;
		}

		if (InKeep(*Ingredient))
		{
			Ingredients.Add(Ingredient);
		}
	}

	return Ingredients;
}

AssetProvenance::EAllActionsIncluded FindAllActionsIncluded(const FJsonObject& InManifest)
{
	const TArray<TSharedPtr<FJsonObject>> ActionAssertions =
		WorkingStoreJsonUtils::FindAssertionBodies(InManifest, Keys::Standard::Assertions::ActionsLabelPrefix);
	if (ActionAssertions.IsEmpty())
	{
		return AssetProvenance::EAllActionsIncluded::Unstated;
	}

	// Any record admitting that actions are missing makes the manifest as a whole incomplete, whatever the others claim.
	const bool bAnyStatesNo = ActionAssertions.ContainsByPredicate([](const TSharedPtr<FJsonObject>& InAssertion)
	{
		bool bAllIncluded = true;
		return InAssertion->TryGetBoolField(Keys::Standard::Assertions::AllActionsIncludedField, bAllIncluded) && !bAllIncluded;
	});
	if (bAnyStatesNo)
	{
		return AssetProvenance::EAllActionsIncluded::No;
	}

	// Completeness is claimed only where every record claims it: one that says nothing leaves room for actions it does not list.
	const bool bAnyLeavesUnstated = ActionAssertions.ContainsByPredicate([](const TSharedPtr<FJsonObject>& InAssertion)
	{
		bool bAllIncluded = false;
		return !InAssertion->TryGetBoolField(Keys::Standard::Assertions::AllActionsIncludedField, bAllIncluded);
	});
	return bAnyLeavesUnstated ? AssetProvenance::EAllActionsIncluded::Unstated : AssetProvenance::EAllActionsIncluded::Yes;
}
}

#endif // WITH_C2PA
