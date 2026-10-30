// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MIR/MIRInternal.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MaterialExpression.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

#if WITH_EDITOR

namespace MIR {

FSubgraphContext* FSubgraphContext::Create(FMemStackBase& Allocator, UMaterialExpression* InSubgraphExpression, FName InName, FSubgraphContext* InParent, int32 InNumInputs, TConstArrayView<FSubgraphOutputMapping> InOutputs, FMaterialParameterInfo const& InParameterOwner)
{
	const int32 NumInputBitFieldPages = (InNumInputs + 63) / 64;

	FSubgraphContext* Ctx = (FSubgraphContext*) Allocator.Alloc(sizeof(FSubgraphContext) + InOutputs.NumBytes(), alignof(FSubgraphContext));
	Ctx->SubgraphExpression = InSubgraphExpression;
	Ctx->Parent = InParent;
	Ctx->Name = InName;
	Ctx->NumInputs = InNumInputs;
	Ctx->InputInsightsBitField = InNumInputs ? (uint64*) Allocator.Alloc(sizeof(uint64) * NumInputBitFieldPages, alignof(uint64)) : nullptr;
	FMemory::Memzero(Ctx->InputInsightsBitField, sizeof(uint64) * NumInputBitFieldPages);
	Ctx->NumOutputs = InOutputs.Num();
	Ctx->ParameterOwner = InParameterOwner;
	FMemory::Memcpy(Ctx->Outputs, InOutputs.GetData(), InOutputs.NumBytes());
	return Ctx;
}

} // namespace MIR

namespace MIR::Internal {

// Appends a "Called from: outer -> ... -> inner" trail tracing Subgraph back to root.
static void AppendSubgraphCallstack(const FSubgraphContext* Subgraph, FString& OutString)
{
	if (!Subgraph || !Subgraph->SubgraphExpression)
	{
		return;
	}

	// Collect non-root frames inner-most first, then print in reverse to get the call sequence.
	TArray<const FSubgraphContext*, TInlineAllocator<8>> Chain;
	for (const FSubgraphContext* Ctx = Subgraph; Ctx; Ctx = Ctx->Parent)
	{
		if (Ctx->SubgraphExpression)
		{
			Chain.Add(Ctx);
		}
	}

	OutString.Append(TEXT("\n  Called from: "));
	for (int32 i = Chain.Num() - 1; i >= 0; --i)
	{
		if (i != Chain.Num() - 1)
		{
			OutString.Append(TEXT(" -> "));
		}
		const FSubgraphContext* Ctx = Chain[i];
		OutString.Append(Ctx->Name.IsNone() ? Ctx->SubgraphExpression->GetName() : Ctx->Name.ToString());
	}
}

void ReportError(FModule* Module, UMaterialExpression* Expression, const FSubgraphContext* Subgraph, FString Message, uint32 ReportIndex)
{
	// Prepend a "(Node Type)" hint when the source expression is known. ChopCount strips the
	// "MaterialExpression" prefix so the displayed name is the short, user-recognizable class name.
	if (Expression)
	{
		const int32 ChopCount = FCString::Strlen(TEXT("MaterialExpression"));
		const FString& ClassName = Expression->GetClass()->GetName();
		Message = FString::Printf(TEXT("(Node %s) %s"), *ClassName + ChopCount, *Message);
	}

	// Append the subgraph callstack when the source isn't at root, so users can navigate from the
	// reported error to the outermost function/layer call that led to it.
	AppendSubgraphCallstack(Subgraph, Message);

	Module->AddError(Expression, MoveTemp(Message), ReportIndex);
}

void AppendMissingPackageDependencies(const UObject* Object, FString& InOutMessage)
{
	IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	if (!Object || !AssetRegistry)
	{
		return;
	}

	// The asset registry keeps the import table's dependencies even when the import failed to load.
	const FName PackageName = Object->GetPackage()->GetFName();
	TArray<FName> Dependencies;
	AssetRegistry->GetDependencies(PackageName, Dependencies, UE::AssetRegistry::EDependencyCategory::Package);

	FString Missing;
	for (FName Dependency : Dependencies)
	{
		const FString DependencyName = Dependency.ToString();
		if (!FPackageName::IsScriptPackage(DependencyName) && !FPackageName::IsVersePackage(DependencyName) && !FPackageName::DoesPackageExist(DependencyName))
		{
			Missing += Missing.IsEmpty() ? DependencyName : (TEXT(", ") + DependencyName);
		}
	}

	if (!Missing.IsEmpty())
	{
		InOutMessage += FString::Printf(TEXT("\nMissing package dependencies are: %s"), *Missing);
	}
}

} // namespace MIR::Internal

#endif
