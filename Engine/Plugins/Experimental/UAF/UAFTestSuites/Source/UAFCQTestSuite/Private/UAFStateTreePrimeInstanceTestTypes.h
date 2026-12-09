// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IObjectChooser.h"
#include "UAF/AnimNodeCore/IUAFAnimNodeDescPrimeInstance.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDesc.h"
#include "UAF/AnimNodeCore/UAFAnimNodeDescEx.h"
#include "UAF/AnimNodeCore/UAFModifierAnimNodeDesc.h"
#include "UAF/AnimNodes/UAFSequencePlayerNode.h"

#include "UAFStateTreePrimeInstanceTestTypes.generated.h"

/** What FUAFCountingPrimeInstanceNodeDesc primes: a token the consumer can check. */
USTRUCT()
struct FUAFPrimeInstanceTestData
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Token = 0;
};

/**
 * Anim node descriptor that counts how it was asked to decide: ahead of time (PrimeInstance), by consuming
 * primed instance data at creation, or by deciding on its own at creation. Instantiates a sequence player with no sequence.
 */
USTRUCT()
struct FUAFCountingPrimeInstanceNodeDesc : public UE::UAF::FUAFAnimNodeDesc
#if CPP
, public UE::UAF::IUAFAnimNodeDescPrimeInstance
#endif
{
	GENERATED_BODY()

	UPROPERTY()
	bool bValid = true;

	UPROPERTY()
	int32 Token = 7;

	static int32 PrimeCalls;
	static int32 ConsumedCalls;
	static int32 DecidedCalls;
	static int32 LastConsumedToken;

	static void ResetCounters()
	{
		PrimeCalls = 0;
		ConsumedCalls = 0;
		DecidedCalls = 0;
		LastConsumedToken = INDEX_NONE;
	}

	virtual UE::UAF::FUAFAnimNodePtr CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const override
	{
		if (const FUAFPrimeInstanceTestData* Primed = UE::UAF::AnimNodePrimeInstance::ConsumeFromScope<FUAFPrimeInstanceTestData>(Context, this))
		{
			++ConsumedCalls;
			LastConsumedToken = Primed->Token;
		}
		else
		{
			++DecidedCalls;
		}
		return Inner.CreateInstance(Context);
	}

	virtual void* GetInterface(UE::UAF::FUAFAnimNodeDescInterfaceId Id, UE::UAF::FUAFAnimNodeDescVisitorStack& VisitorStack) override
	{
		if (Id == UE::UAF::IUAFAnimNodeDescPrimeInstance::InterfaceId)
		{
			return static_cast<UE::UAF::IUAFAnimNodeDescPrimeInstance*>(this);
		}
		return nullptr;
	}

	virtual bool PrimeInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context, UE::UAF::FUAFAnimNodePrimedInstanceData& OutPrimedInstanceData) const override
	{
		++PrimeCalls;
		if (!bValid)
		{
			return false;
		}
		OutPrimedInstanceData.Data.InitializeAs<FUAFPrimeInstanceTestData>();
		OutPrimedInstanceData.Data.GetMutable<FUAFPrimeInstanceTestData>().Token = Token;
		return true;
	}

private:
	UPROPERTY()
	UE::UAF::FUAFSequencePlayerNodeDesc Inner;
};

/**
 * Modifier that records the order in which the prime walk reached it, whether creation found its own primed instance data in scope, and
 * when it was discarded. Passes its input through untouched.
 */
USTRUCT()
struct FUAFCountingPrimeInstanceModifierDesc : public UE::UAF::FUAFModifierAnimNodeDesc
#if CPP
, public UE::UAF::IUAFAnimNodeDescPrimeInstance
#endif
{
	GENERATED_BODY()

	UPROPERTY()
	int32 Token = 0;

	// Tokens in the order the walk reached them
	static TArray<int32> VisitOrder;
	static int32 ConsumedCalls;
	static int32 DecidedCalls;

	static void ResetCounters()
	{
		VisitOrder.Reset();
		ConsumedCalls = 0;
		DecidedCalls = 0;
	}

	virtual UE::UAF::FUAFAnimNodePtr CreateInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context) const override
	{
		if (UE::UAF::AnimNodePrimeInstance::ConsumeFromScope(Context, this) != nullptr)
		{
			++ConsumedCalls;
		}
		else
		{
			++DecidedCalls;
		}
		return Input.IsValid() ? Input->CreateInstance(Context) : UE::UAF::FUAFAnimNodePtr();
	}

	virtual void* GetInterface(UE::UAF::FUAFAnimNodeDescInterfaceId Id, UE::UAF::FUAFAnimNodeDescVisitorStack& VisitorStack) override
	{
		void* Result = UE::UAF::FUAFModifierAnimNodeDesc::GetInterface(Id, VisitorStack);
		if (Id == UE::UAF::IUAFAnimNodeDescPrimeInstance::InterfaceId)
		{
			return static_cast<UE::UAF::IUAFAnimNodeDescPrimeInstance*>(this);
		}
		return Result;
	}

	virtual bool PrimeInstance(UE::UAF::FUAFAnimGraphUpdateContext& Context, UE::UAF::FUAFAnimNodePrimedInstanceData& OutPrimedInstanceData) const override
	{
		VisitOrder.Add(Token);
		return true;
	}
};

/** Chooser result that counts evaluations and hands a node descriptor to the chooser player, like FAnimNodeResult does. */
USTRUCT()
struct FUAFCountingChooserNodeResult : public FObjectChooserBase
{
	GENERATED_BODY()

	UPROPERTY()
	UE::UAF::FUAFAnimNodeDescEx NodeData;

	static int32 ChooseCalls;

	virtual UObject* ChooseObject(FChooserEvaluationContext& Context) const final override;
	virtual EIteratorStatus IterateObjects(FChooserEvaluationContext& Context, FObjectChooserIteratorCallback Callback) const final override;
};
