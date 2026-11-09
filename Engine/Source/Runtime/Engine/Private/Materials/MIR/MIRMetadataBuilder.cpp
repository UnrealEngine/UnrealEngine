// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MIR/MIRMetadataBuilder.h"
#include "Algo/AnyOf.h"

#if WITH_EDITOR

#include "Materials/MIR/MIRInternal.h"
#include "Materials/MIR/MIRTypes.h"
#include "Materials/MIR/MIRUtils.h"
#include "Materials/MIR/MIRValues.h"
#include "Materials/MaterialExpression.h"

namespace MIR
{

using FValueContextInsight = FMaterialInsights::FValueContextInsight;
using FValueOriginInsight = FMaterialInsights::FValueOriginInsight;
using FConnectionInsight = FMaterialInsights::FConnectionInsight;

static const FValueContextInsight* InternContext(FMetadataBuilder& Builder, const FValueContextInsight* Parent, const UMaterialExpression* SubgraphExpression)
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

static const FValueOriginInsight* InternOrigin(FMetadataBuilder& Builder, UMaterialExpression* OriginExpression, const FValueContextInsight* Context)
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

void FMetadataBuilder::Setup(FMaterialInsights* InInsights)
{
	Insights = InInsights;
	ContextKeyToInsight.Empty();
	ValueOriginInsightSet.Empty();
	ValueContextInsightSet.Empty();
	ValueToSource.Empty();
	ConnectionInsightsData.Empty();
	ScalarizedOperators.Empty();
	CurrentOrigin = nullptr;
	CurrentSubgraph = nullptr;
}

void FMetadataBuilder::OnSubgraphContextCreated(const FSubgraphContext* Context, const FSubgraphContext* ParentContext, const UMaterialExpression* SubgraphExpression)
{
	if (!Insights)
	{
		return;
	}

	const FValueContextInsight* ParentInsight = ContextKeyToInsight.FindRef(ParentContext);

	// A null SubgraphExpression means "not a real scope", so we skip creating a node and just reuse the parent's.
	// That way chains stay clean and equivalent origins dedupe to the same entry.
	const FValueContextInsight* ContextInsight = SubgraphExpression ? InternContext(*this, ParentInsight, SubgraphExpression) : ParentInsight;

	ContextKeyToInsight.Add(Context, ContextInsight);
}

void FMetadataBuilder::OnEnteredExpression(UMaterialExpression* OriginExpression, const FSubgraphContext* Context)
{
	// Track the subgraph regardless of whether insights are enabled. Error reporting relies on it.
	CurrentSubgraph = Context;

	if (!Insights)
	{
		return;
	}

	const FValueContextInsight* ContextInsight = ContextKeyToInsight.FindRef(Context);
	CurrentOrigin = InternOrigin(*this, OriginExpression, ContextInsight);
}

void FMetadataBuilder::OnValueEmitted(const MIR::FValue* NewValue, UMaterialExpression* SourceExpression)
{
	// FindOrAdd preserves the first recorded source: deduped re-emissions don't overwrite the original.
	if (NewValue && SourceExpression)
	{
		ValueToSource.FindOrAdd(NewValue, FValueSource{ SourceExpression, CurrentSubgraph });
	}

	if (!Insights || !CurrentOrigin)
	{
		return;
	}
	Insights->ValueOriginInsights.AddUnique(NewValue, CurrentOrigin);
}

FMetadataBuilder::FValueSource FMetadataBuilder::FindValueSource(const MIR::FValue* Value) const
{
	if (!Value)
	{
		return {};
	}

	const FValueSource* Found = ValueToSource.Find(Value);
	return Found ? *Found : FValueSource{};
}

void FMetadataBuilder::OnOperatorScalarized(const MIR::FValue* VectorResult, const MIR::FValue* ScalarResult)
{
	if (!Insights || !VectorResult || !ScalarResult || VectorResult == ScalarResult)
	{
		return;
	}

	ScalarizedOperators.Add(VectorResult, ScalarResult);
}

const MIR::FValue* FMetadataBuilder::ResolveScalarizedOperator(const MIR::FValue* Value) const
{
	while (const MIR::FValue* const* ScalarResult = ScalarizedOperators.Find(Value))
	{
		Value = *ScalarResult;
	}
	return Value;
}

void FMetadataBuilder::OnConnection(const UObject* InputObject, int32 InputIndex, const UMaterialExpression* OutputExpression, int32 OutputIndex, const MIR::FValue* OutputValue, const MIR::FValue* ConsumerValue)
{
	if (!Insights || !OutputValue || OutputValue->Type.IsPoison() || !OutputExpression)
	{
		return;
	}

	FConnectionInsight Insight {
		.InputObject = InputObject,
		.OutputExpression = OutputExpression,
		.InputIndex = InputIndex,
		.OutputIndex = OutputIndex,
		.ValueType = OutputValue->Type.ToValueType(),
		.bIsHalf = false,		// Resolved by FinalizeConnectionInsights after the analyzer's precision passes.
	};

	Insights->ConnectionInsights.Push(Insight);
	ConnectionInsightsData.Push({ OutputValue, ConsumerValue });
}

// Whether Value resolved a precision of its own that a wire can be colored from.
static bool HasOwnPrecision(const MIR::FValue* Value)
{
	if (!Value)
	{
		return false;
	}

	// The Analysis_Half flag is only conclusive if the analyzer actually reached this value.  Values go unvisited
	// whenever their subgraph didn't survive to the final module, generally due to operator folding.
	if (!EnumHasAnyFlags(Value->Flags, MIR::EValueFlags::AnalyzedInAllStagesMask))
	{
		return false;
	}

	// Constants are analyzed but have no precision of their own to report: they are precision-polymorphic and
	// adopt whatever the consumer needs.  The forward pass doesn't attempt to set precision on these.
	if (Value->IsConstant())
	{
		return false;
	}

	return true;
}

// Resolves the precision a wire should be colored at from the value that consumes it, for producers that carry no
// precision of their own.  Returns false when the consumer can't answer either, leaving the wire unresolved.
//
// This mirrors the consumer precision scope FEntryPointCodeGen::LowerInstruction pushes onto its operands, so the
// color matches what the operand is actually emitted at rather than guessing.
static bool TryGetPrecisionFromConsumer(const MIR::FValue* Consumer, bool& bOutIsHalf)
{
	if (!Consumer || !EnumHasAnyFlags(Consumer->Flags, MIR::EValueFlags::AnalyzedInAllStagesMask))
	{
		return false;
	}

	// A constant consumer imposes nothing -- it forwards its own enclosing scope, which isn't recorded here.
	if (Consumer->IsConstant())
	{
		return false;
	}

	// Texture reads pin their operands to full regardless of the precision the read itself resolved to.
	if (!MIR::ConsumerImposesPrecisionOnOperands(Consumer))
	{
		bOutIsHalf = false;
		return true;
	}

	// A half consumer only reads its operands as half when at least one of its operands is already half.
	bOutIsHalf = Consumer->HasFlags(MIR::EValueFlags::Analysis_Half | MIR::EValueFlags::Analysis_HalfOperand);
	return true;
}

void FMetadataBuilder::FinalizeConnectionInsights()
{
	if (!Insights)
	{
		return;
	}

	TArray<FConnectionInsight>& ConnectionInsights = Insights->ConnectionInsights;
	const int32 Count = ConnectionInsights.Num();
	checkSlow(Count == ConnectionInsightsData.Num());

	for (int32 Index = 0; Index < Count; ++Index)
	{
		const MIR::FValue* Producer = ConnectionInsightsData[Index].Output;
		if (!Producer)
		{
			continue;
		}

		// A value computed in a loop body depends on the scope of the loop in some entry point. Resolved through scalarization,
		// as the splat wrapper of a scalarized operator may be dead while the operator underneath it is live.
		if (const MIR::FInstruction* ProducerInstr = MIR::AsInstruction(ResolveScalarizedOperator(Producer)))
		{
			ConnectionInsights[Index].bInLoop = Algo::AnyOf(ProducerInstr->Linkage, [](const MIR::FInstructionLinkage& Linkage) { return Linkage.ScopeMask != 0; });
		}

		// A producer with no precision of its own may just be the splat wrapper a scalarized operator returned, in
		// which case the scalar operator underneath it is the value that really carries this wire.
		if (!HasOwnPrecision(Producer))
		{
			Producer = ResolveScalarizedOperator(Producer);
		}

		if (HasOwnPrecision(Producer))
		{
			ConnectionInsights[Index].bIsHalf = Producer->HasFlags(MIR::EValueFlags::Analysis_Half);
			continue;
		}

		// The producing value can't answer, so the wire carries whatever precision its consumer emits it at.
		// Resolved through scalarization unconditionally: a scalarized consumer never reads its operands through the
		// splat wrapper, so the wrapper's own precision would describe the wrong instruction.
		bool bInheritedIsHalf = false;
		if (TryGetPrecisionFromConsumer(ResolveScalarizedOperator(ConnectionInsightsData[Index].Consumer), bInheritedIsHalf))
		{
			ConnectionInsights[Index].bIsHalf = bInheritedIsHalf;
			ConnectionInsights[Index].bPrecisionInherited = true;
			continue;
		}

		ConnectionInsights[Index].bPrecisionUnresolved = true;
	}

	// Side-tables have served their purpose; release them so the builder can be reused.
	ConnectionInsightsData.Empty();
	ScalarizedOperators.Empty();
}

bool FMetadataBuilder::FValueOriginInsightKeyFuncs::Matches(KeyInitType A, KeyInitType B)
{
	return A->OriginExpression == B->OriginExpression && A->Context == B->Context;
}

uint32 FMetadataBuilder::FValueOriginInsightKeyFuncs::GetKeyHash(KeyInitType Key)
{
	return HashCombineFast(GetTypeHash(Key->OriginExpression), GetTypeHash(Key->Context));
}

bool FMetadataBuilder::FValueContextInsightKeyFuncs::Matches(KeyInitType A, KeyInitType B)
{
	return A->Parent == B->Parent && A->SubgraphExpression == B->SubgraphExpression;
}

uint32 FMetadataBuilder::FValueContextInsightKeyFuncs::GetKeyHash(KeyInitType Key)
{
	return HashCombineFast(GetTypeHash(Key->Parent), GetTypeHash(Key->SubgraphExpression));
}

} // namespace MIR

#endif // WITH_EDITOR
