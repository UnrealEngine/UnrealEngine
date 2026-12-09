// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChooserPlayerTraitData.h"
#include "ChooserTypes.h"
#include "UAFAnimChooser.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFTransitionDesc.h"
#include "UAF/AnimNodes/IUAFAnimNodeTimeline.h"
#include "UAF/AnimNodes/UAFBlendStackNode.h"

#include "UAFChooserPlayerNodeBase.generated.h"

namespace UE::UAF::Chooser
{

// Converts a Chooser plugin evaluation frequency to the UAF evaluation frequency.
// OnInitialUpdate and OnBecomeRelevant both convert to OnCreate.
UAFCHOOSER_API EUAFChooserEvaluationFrequency ConvertLegacyEvaluationFrequency(EChooserEvaluationFrequency LegacyEvaluationFrequency);

USTRUCT(BlueprintType)
struct FUAFChooserPlayerNodeSettings : public FUAFChooserPlayerSettings
{
	GENERATED_BODY()

	const FUAFAnimNodeDesc* AnimNodeData = nullptr;
};

// A chooser result decided ahead of CreateInstance
USTRUCT()
struct FUAFChooserPrimedInstanceData
{
	GENERATED_BODY()

	// UObject::StaticClass() when a row chose a node without an asset
	UPROPERTY()
	TObjectPtr<UObject> ChosenObject = nullptr;

	UPROPERTY()
	FUAFChooserPlayerNodeSettings ChosenSettings;
};

struct FUAFChooserPlayerBaseDesc;

// Base class for Chooser Player and Proxy Player nodes
// Contains all the logic except the actual node selection logic which is overridden in ChooseNewObject
// The blend stack transitions between the selected animations
class FUAFChooserPlayerNodeBase : public FUAFBlendStackNode
{
public:
	UAFCHOOSER_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
	virtual UStruct* GetDebugStruct() const override;
#endif

protected:
	UAFCHOOSER_API FUAFChooserPlayerNodeBase(FUAFAnimGraphUpdateContext& Context, const FUAFChooserPlayerBaseDesc& InDesc);

	// Selects a new animation and transitions the blend stack towards it.
	void ChooseNewAnimation(FUAFAnimGraphUpdateContext& Context);

	// Transitions to the selection when it differs from the current one
	void ApplySelection(FUAFAnimGraphUpdateContext& Context, UObject* Result, const FUAFChooserPlayerNodeSettings& Settings);

	// Child classes override this to select anim node desc / asset
	virtual bool ChooseNewObject(FUAFAnimGraphUpdateContext& AnimContext, FChooserEvaluationContext& ChooserContext, UObject* &OutObject) = 0;
	
	// helper for creating a node instance after selection from Context + Result Object
	static FUAFAnimNodePtr CreateChildInstance(FUAFAnimGraphUpdateContext& Context, UObject* Result,
										const FUAFChooserPlayerNodeSettings& Settings, TObjectPtr<UMirrorDataTable> MirrorTable);

	// properties for determining if a new selection is actually new
	const FUAFAnimNodeDesc* CurrentSelectionNodeData = nullptr;
	const FUAFGraphFactoryAsset* CurrentSelectionAssetData = nullptr;
	const UObject* CurrentSelectionObject = nullptr;
	float CurrentStartTime = 0;
	bool CurrentMirror = false;
	uint32 CurrentCurveOverridesHash = 0;

	float CachedCurrentTime = 0;

	// Set when creation already started the child from primed instance data, so the first update does not choose again
	bool bSkipNextChoose = false;

#if UE_UAF_ENABLE_ANIM_NODE_INTERFACE_CACHING
	TUAFAnimNodeInterfaceCache<IUAFAnimNodeTimeline> CachedTimelineInterface;
#endif
	
private:
	const FUAFChooserPlayerBaseDesc& Desc;
};

// Base struct for chooser player node descriptors.
USTRUCT(meta = (Hidden))
struct FUAFChooserPlayerBaseDesc : public FUAFAnimNodeDesc
{
	GENERATED_BODY()

	// Mirror Data Table to use when mirrored playback is requested by Settings.Mirror
	UPROPERTY(EditAnywhere, Category = Properties)
	TObjectPtr<UMirrorDataTable> MirrorDataTable;

	// How often the node evaluates its selection.
	// Auto uses the Evaluation Frequency set on the chooser asset, and resolves to OnCreate on a proxy player.
	// This property is not named EvaluationFrequency because older assets load that name into EvaluationFrequency_DEPRECATED.
	UPROPERTY(EditAnywhere, Category = Properties, DisplayName = "Evaluation Frequency", meta = (ShowOnNode))
	EUAFChooserEvaluationFrequency EvaluationFrequencyMode = EUAFChooserEvaluationFrequency::Auto;

#if WITH_EDITORONLY_DATA
	// Loading converts this value into EvaluationFrequencyMode when a package predates the UAFChooser custom version.
	// The default must stay OnBecomeRelevant because older packages omit the property when it holds OnBecomeRelevant.
	UPROPERTY()
	EChooserEvaluationFrequency EvaluationFrequency_DEPRECATED = EChooserEvaluationFrequency::OnBecomeRelevant;
#endif

	// How to transition between animations
	UPROPERTY(EditAnywhere, NoClear, Category = Properties)
	TInstancedStruct<FUAFTransitionDesc> Transition = MakeDefaultTransitionDesc();

	// Resolves Auto to the frequency the node runs at.
	// The result is never Auto.
	// Auto resolves to OnCreate when no chooser asset sets the frequency.
	UAFCHOOSER_API virtual EUAFChooserEvaluationFrequency GetResolvedEvaluationFrequency() const;

	// The struct ops of each concrete desc call these functions.
	// Struct ops traits are not inherited, so each concrete desc declares WithSerializer, WithPostSerialize and WithImportTextItem.
	bool Serialize(FArchive& Ar);
	UAFCHOOSER_API void PostSerialize(const FArchive& Ar);

protected:
	// The concrete desc passes its own struct, which the base cannot name.
	bool ImportTextItem(const UScriptStruct& Struct, const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText);
};

}

template<>
struct TStructOpsTypeTraits<UE::UAF::Chooser::FUAFChooserPrimedInstanceData> : public TStructOpsTypeTraitsBase2<UE::UAF::Chooser::FUAFChooserPrimedInstanceData>
{
	enum
	{
		// AnimNodeData and AssetData are not properties
		WithCopy = true,
	};
};
