// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChooserTypes.h"
#include "CoreTypes.h"
#include "UAF/UAFAssetData.h"
#include "UAFAnimChooser.h"

#include "UAFGraphFactoryAsset_Chooser.generated.h"

USTRUCT(DisplayName="Chooser Asset")
struct FUAFGraphFactoryAsset_Chooser : public FUAFGraphFactoryAsset
{
	GENERATED_BODY()

	FUAFGraphFactoryAsset_Chooser() = default;
	FUAFGraphFactoryAsset_Chooser(const UUAFAnimChooserTable* InChooserTable) : ChooserTable(InChooserTable) {}

	virtual bool Validate() const override { return ChooserTable != nullptr; }

	UAFCHOOSER_API virtual void GetObjectReferences(TArray<const UObject*>& OutReferencedObjects) const override;

	UPROPERTY(EditAnywhere, Category = Chooser)
	TObjectPtr<const UUAFAnimChooserTable> ChooserTable;

	// How often the chooser is evaluated.
	// Auto uses the Evaluation Frequency set on the chooser asset.
	// This property is not named EvaluationFrequency because older assets load that name into EvaluationFrequency_DEPRECATED.
	UPROPERTY(EditAnywhere, Category = Settings, DisplayName = "Evaluation Frequency")
	EUAFChooserEvaluationFrequency EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::Auto;

#if WITH_EDITORONLY_DATA
	// Loading converts this value into EvaluationFrequencyMode when a package predates the UAFChooser custom version.
	// The default must stay OnBecomeRelevant because older packages omit the property when it holds OnBecomeRelevant.
	UPROPERTY()
	EChooserEvaluationFrequency EvaluationFrequency_DEPRECATED = EChooserEvaluationFrequency::OnBecomeRelevant;
#endif

	// Resolves Auto to the Evaluation Frequency set on ChooserTable.
	// The result is never Auto.
	UAFCHOOSER_API EUAFChooserEvaluationFrequency GetResolvedEvaluationFrequency() const;

	bool Serialize(FArchive& Ar);
	UAFCHOOSER_API void PostSerialize(const FArchive& Ar);
	bool ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
};

template<>
struct TStructOpsTypeTraits<FUAFGraphFactoryAsset_Chooser> : public TStructOpsTypeTraitsBase2<FUAFGraphFactoryAsset_Chooser>
{
	enum
	{
		WithSerializer = true,
		WithPostSerialize = true,
		WithImportTextItem = true,
	};
};
