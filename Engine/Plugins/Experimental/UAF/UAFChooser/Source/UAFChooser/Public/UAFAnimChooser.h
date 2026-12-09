// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Chooser.h"
#include "UAFAnimChooser.generated.h"

/** How often a chooser player or proxy player node evaluates its selection. */
UENUM()
enum class EUAFChooserEvaluationFrequency : uint8
{
	/**
	 * Uses the Evaluation Frequency set on the chooser asset.
	 * A proxy player has no chooser asset and uses OnCreate.
	 * Only player nodes offer Auto, because the chooser asset hides Auto.
	 */
	Auto,
	/** Evaluates the selection once, when the node is created. */
	OnCreate,
	/** Evaluates the selection on every update. */
	OnUpdate,
	/** Evaluates the selection when the playing animation loops or finishes. */
	OnLoop,
};

/**
* UAF specific subclass of chooser table, for selecting assets which can generate anim graphs
*/
UCLASS()
class UUAFAnimChooserTable : public UChooserTable
{
	GENERATED_UCLASS_BODY()
public:
	UUAFAnimChooserTable() {}

	virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;

	/**
	 * How often a Chooser Player node set to Auto evaluates this chooser.
	 * A node with an explicit Evaluation Frequency ignores this value.
	 */
	UPROPERTY(EditAnywhere, Category = "Evaluation", meta = (InvalidEnumValues = "Auto"))
	EUAFChooserEvaluationFrequency EvaluationFrequency = EUAFChooserEvaluationFrequency::OnCreate;

	/**
	 * Resolves a node's Evaluation Frequency against a chooser asset.
	 * Auto takes the asset's Evaluation Frequency, and resolves to OnCreate when Chooser is null or holds Auto.
	 * The result is never Auto.
	 */
	static EUAFChooserEvaluationFrequency ResolveEvaluationFrequency(EUAFChooserEvaluationFrequency NodeEvaluationFrequency, const UUAFAnimChooserTable* Chooser);

	// UAF chooser tables build their Parameters from their own UAF shared variables (see
	// FUAFAnimationChooserInitializer), so inheriting a signature from a shared UChooserSignature asset
	// doesn't apply here.  This hides the Signature picker and ignores any Signature that is set.
	virtual bool SupportsSignatureAsset() const override { return false; }
};
