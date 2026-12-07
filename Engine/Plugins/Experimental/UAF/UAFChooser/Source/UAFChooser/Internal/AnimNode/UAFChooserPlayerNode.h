// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationRuntime.h"
#include "AnimNextExecuteContext.h"
#include "ChooserPlayerTraitData.h"
#include "UAFAnimChooser.h"
#include "ChooserTypes.h"
#include "EvaluationVM/EvaluationProgram.h"
#include "Graph/RigUnit_AnimNextBase.h"
#include "UAF/AnimNodeCore/IUAFAnimNodeDescPrimeInstance.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescHasAsset.h"
#include "AnimNode/UAFChooserPlayerNodeBase.h"

#include "UAFChooserPlayerNode.generated.h"

namespace UE::UAF::Chooser
{

struct FUAFChooserPlayerNodeDesc;
	

class FUAFChooserPlayerNode : public FUAFChooserPlayerNodeBase
{
public:
	typedef FUAFChooserPlayerNodeDesc DescType;
	
	UAFCHOOSER_API FUAFChooserPlayerNode(FUAFAnimGraphUpdateContext& Context, const FUAFChooserPlayerNodeDesc& InDesc);

	// helper function for creating an instance from a Chooser.
	// if EvaluationFrequency is not set to OnLoop or OnUpdate, this function will evaluate the chooser immediately, and create an instance for the selected result
	UAFCHOOSER_API static FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context, const FUAFChooserPlayerNodeDesc& Desc);

	// Evaluates the chooser; returns true when a row chose something
	UAFCHOOSER_API static bool EvaluateChooser(FUAFAnimGraphUpdateContext& Context, const UUAFAnimChooserTable* Chooser, UObject*& OutChosenObject, FUAFChooserPlayerNodeSettings& OutChosenSettings);

	UAFCHOOSER_API virtual void PreUpdate(FUAFAnimGraphUpdateContext& Context) override;

#if UAF_TRACE_ENABLED
	virtual FString GetDebugName() const override;
	virtual UStruct* GetDebugStruct() const override;
#endif

protected:
	virtual bool ChooseNewObject(FUAFAnimGraphUpdateContext& AnimContext, FChooserEvaluationContext& ChooserContext, UObject*& OutObject) override;

private:
	const FUAFChooserPlayerNodeDesc& Desc;
};
	
// Chooser Player evaluates a UUAFChooserTable to select and play an Anim Node.
// Chooser can be evaluated OnCreate (currently labeled as OnBecomeRelevant/OnInitialUpdate), OnLoop (requires a looping child node), or OnUpdate.
// When set to OnCreate, the ChooserPlayerNode instance will not be created at all... the NodeDesc will immediately evaluate Chooser and instantiate the selected entry.
// Chooser tables can use regular Asset results for assets which have a registered node factory,
//   or can use AnimNode results for more control over settings, or to play nodes with no associated asset type.
USTRUCT(DisplayName="Chooser Player")
struct FUAFChooserPlayerNodeDesc : public FUAFChooserPlayerBaseDesc
#if CPP
, public IUAFAnimNodeDescHasAsset
, public IUAFAnimNodeDescPrimeInstance
#endif
{
	GENERATED_BODY()


	// Chooser to play. Edited via the FUAFAnimNodeDescEx asset selector, which hides this property in-place
	// (see GetAssetPropertyName).
	UPROPERTY(EditAnywhere, Category = Properties)
	TObjectPtr<UUAFAnimChooserTable> Chooser;

	virtual UObject* GetAsset() const override { return Chooser; }
	virtual FName GetAssetPropertyName() const override { return GET_MEMBER_NAME_CHECKED(FUAFChooserPlayerNodeDesc, Chooser); }

	// Evaluates the chooser once, ahead of CreateInstance
	UAFCHOOSER_API virtual bool PrimeInstance(FUAFAnimGraphUpdateContext& Context, FUAFAnimNodePrimedInstanceData& OutPrimedInstanceData) const override;

	UAFCHOOSER_API virtual FUAFAnimNodePtr CreateInstance(FUAFAnimGraphUpdateContext& Context) const override;
	UAFCHOOSER_API virtual void* GetInterface(FUAFAnimNodeDescInterfaceId InterfaceId, FUAFAnimNodeDescVisitorStack& VisitorStack) override;
};

}
