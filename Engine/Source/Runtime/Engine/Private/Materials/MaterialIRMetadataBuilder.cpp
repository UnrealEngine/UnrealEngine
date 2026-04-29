// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialIRMetadataBuilder.h"

#if WITH_EDITOR

#include "Materials/MaterialIRTypes.h"
#include "Materials/MaterialIRUtils.h"
#include "Materials/MaterialExpression.h"

namespace MIR
{

using FValueContextInsight = FMaterialInsights::FValueContextInsight;
using FValueOriginInsight = FMaterialInsights::FValueOriginInsight;
using FConnectionInsight = FMaterialInsights::FConnectionInsight;

static const FValueContextInsight* InternContext(FMaterialIRMetadataBuilder& Builder, const FValueContextInsight* Parent, const UMaterialExpression* SubgraphExpression)
{
	FValueContextInsight Prototype;
	Prototype.Parent = Parent;
	Prototype.SubgraphExpression = SubgraphExpression;

	if (const FValueContextInsight* const* Existing = Builder.ValueContextInsightSet.Find(&Prototype))
	{
		return *Existing;
	}

	auto Node = MIR::MemStackAlloc<FValueContextInsight>(Builder.Insights->Allocator);
	Node->Parent = Parent;
	Node->SubgraphExpression = SubgraphExpression;
	Builder.ValueContextInsightSet.Add(Node);

	return Node;
}

static const FValueOriginInsight* InternOrigin(FMaterialIRMetadataBuilder& Builder, UMaterialExpression* OriginExpression, const FValueContextInsight* Context)
{
	FValueOriginInsight Prototype;
	Prototype.OriginExpression = OriginExpression;
	Prototype.Context = Context;

	if (const FValueOriginInsight* const* Existing = Builder.ValueOriginInsightSet.Find(&Prototype))
	{
		return *Existing;
	}

	auto Node = MIR::MemStackAlloc<FValueOriginInsight>(Builder.Insights->Allocator);
	Node->OriginExpression = OriginExpression;
	Node->Context = Context;
	Builder.ValueOriginInsightSet.Add(Node);

	return Node;
}


void FMaterialIRMetadataBuilder::Setup(FMaterialInsights* InInsights)
{
	Insights = InInsights;
	ContextKeyToInsight.Empty();
	ValueOriginInsightSet.Empty();
	ValueContextInsightSet.Empty();
	CurrentOrigin = nullptr;
}

void FMaterialIRMetadataBuilder::OnSubgraphContextCreated(const void* ContextKey, const void* ParentContextKey, const UMaterialExpression* SubgraphExpression)
{
	if (!Insights)
	{
		return;
	}

	const FValueContextInsight* ParentInsight = ContextKeyToInsight.FindRef(ParentContextKey);

	// A null SubgraphExpression means "not a real scope", so we skip creating a node and just reuse the parent's.
	// That way chains stay clean and equivalent origins dedupe to the same entry.
	const FValueContextInsight* ContextInsight = SubgraphExpression ? InternContext(*this, ParentInsight, SubgraphExpression) : ParentInsight;

	ContextKeyToInsight.Add(ContextKey, ContextInsight);
}

void FMaterialIRMetadataBuilder::OnEnteredExpression(UMaterialExpression* OriginExpression, const void* ContextKey)
{
	if (!Insights)
	{
		return;
	}

	const FValueContextInsight* Context = ContextKeyToInsight.FindRef(ContextKey);
	CurrentOrigin = InternOrigin(*this, OriginExpression, Context);
}

void FMaterialIRMetadataBuilder::OnValueEmitted(const MIR::FValue* NewValue)
{
	if (!Insights || !CurrentOrigin)
	{
		return;
	}
	Insights->ValueOriginInsights.AddUnique(NewValue, CurrentOrigin);
}

void FMaterialIRMetadataBuilder::OnConnection(const UObject* InputObject, int32 InputIndex, const UMaterialExpression* OutputExpression, int32 OutputIndex, MIR::FType Type)
{
	if (!Insights || Type.IsPoison() || !OutputExpression)
	{
		return;
	}

	FConnectionInsight Insight {
		.InputObject = InputObject,
		.OutputExpression = OutputExpression,
		.InputIndex = InputIndex,
		.OutputIndex = OutputIndex,
		.ValueType = Type.ToValueType(),
	};

	Insights->ConnectionInsights.Push(Insight);
}

bool FMaterialIRMetadataBuilder::FValueOriginInsightKeyFuncs::Matches(KeyInitType A, KeyInitType B)
{
	return A->OriginExpression == B->OriginExpression && A->Context == B->Context;
}

uint32 FMaterialIRMetadataBuilder::FValueOriginInsightKeyFuncs::GetKeyHash(KeyInitType Key)
{
	return HashCombineFast(GetTypeHash(Key->OriginExpression), GetTypeHash(Key->Context));
}

bool FMaterialIRMetadataBuilder::FValueContextInsightKeyFuncs::Matches(KeyInitType A, KeyInitType B)
{
	return A->Parent == B->Parent && A->SubgraphExpression == B->SubgraphExpression;
}

uint32 FMaterialIRMetadataBuilder::FValueContextInsightKeyFuncs::GetKeyHash(KeyInitType Key)
{
	return HashCombineFast(GetTypeHash(Key->Parent), GetTypeHash(Key->SubgraphExpression));
}

} // namespace MIR

#endif // WITH_EDITOR
