// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MIR/MIRModule.h"
#include "Containers/UnrealString.h"
#include "Materials/MIR/MIRValues.h"
#include "Materials/MIR/MIRTypes.h"
#include "Materials/MIR/MIRInternal.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "ParameterCollection.h"
#include "RenderUtils.h"

#if WITH_EDITOR

namespace MIR
{

FModule::FModule()
: MyUserData{ Allocator }
{
}

FModule::~FModule()
{
	Empty();
}

void FModule::Empty()
{
	Errors.Empty();
	ShadingModelsFromCompilation = {};
	FunctionHLSLs.Empty();
	ParameterCollections.Empty();
	EnvironmentDefines.Empty();
	IntegerEnvironmentDefines.Empty();
	InternedStrings.Empty();
	TupleTypes.Empty();
	ParameterIdToData.Empty();
	ParameterInfoToId.Empty();
	Statistics = {};
	MIR::ZeroArray(TArrayView<MIR::FValue*>{ PropertyValues, UE_ARRAY_COUNT(PropertyValues) });
	EntryPoints.Empty();
	Values.Empty();
	CompilationOutput = {};
	CustomOutputs.Empty();
	CustomOutputGroups.Empty();
	SubstrateData = {};
	bUsesVertexPosition = 0;
	bUsesSceneDepth = 0;
	bPotentiallyManipulateTexCoords = 0;
	MyUserData.Empty();
	Allocator.Flush();
}

int32 FModule::AddEntryPoint(FStringView Name, MIR::EStage Stage, int32 NumOutputsHint)
{
	uint32 Index = EntryPoints.Num();

	EntryPoints.Push({
		.Name = InternString(Name),
		.Stage = Stage,
		.RootBlock = {},
	});

	EntryPoints.Last().Outputs.Reserve(NumOutputsHint);

	return Index;
}

void FModule::BeginCustomOutputGroup(FStringView Name, int32 NumOutputs, int32 NumEmittedOutputs, int32 EntryPointIndex)
{
	CustomOutputGroups.Push(FCustomOutputGroup{ Name, NumOutputs, NumEmittedOutputs, CustomOutputs.Num(), EntryPointIndex });
}

FStringView FModule::InternString(FStringView InString)
{
	// Precompute the hash first, to be used in both finding and inserting the string into the set of interned strings
	uint32 KeyHash = GetTypeHash(InString);

	// Look for the string in the set of interned strings first, and return existing if found.
	const FStringView* ExistingString = InternedStrings.FindByHash(KeyHash, InString);
	if (ExistingString)
	{
		return *ExistingString;
	}

	// Allocate the buffer to contain the string
	FStringView::ElementType* String = (FStringView::ElementType*)Allocator.PushBytes(InString.NumBytes() + sizeof(FStringView::ElementType), alignof(FStringView::ElementType));

	// Copy the string over to the interned location
	FMemory::Memcpy(String, InString.GetData(), InString.NumBytes());

	// Mark the null-character at the end
	String[InString.Len()] = 0;

	// Make the view
	FStringView View = { String, InString.Len() };

	// Add the new string into the set of interned strings so future fetches of this string will result in the same unique string
	InternedStrings.AddByHash(KeyHash, View);

	return View;
}

TConstArrayView<FType> FModule::FTupleTypeKeyFuncs::GetSetKey(const FTupleType* TupleType)
{
	return TupleType->Elements;
}

bool FModule::FTupleTypeKeyFuncs::Matches(TConstArrayView<FType> A, TConstArrayView<FType> B)
{
	if (A.Num() != B.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < A.Num(); ++Index)
	{
		if (A[Index] != B[Index])
		{
			return false;
		}
	}
	return true;
}

uint32 FModule::FTupleTypeKeyFuncs::GetKeyHash(TConstArrayView<FType> Key)
{
	uint32 Hash = ::GetTypeHash(Key.Num());
	for (const FType& Element : Key)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Element));
	}
	return Hash;
}

const FTupleType* FModule::FindOrAddTupleType(TConstArrayView<FType> Elements)
{
	const uint32 KeyHash = FTupleTypeKeyFuncs::GetKeyHash(Elements);
	if (const FTupleType* const* Existing = TupleTypes.FindByHash(KeyHash, Elements))
	{
		return *Existing;
	}

	for (const FType& Element : Elements)
	{
		checkf(Element.IsStorable() && !(Element.IsPrimitive() && Element.GetPrimitive().IsColumnVector()), TEXT("Tuple elements must be storable and not column vectors, got '%s'."), *Element.GetSpelling());
	}

	// The descriptor and its elements live in the module allocator, as FType is trivially destructible.
	FType* StoredElements = reinterpret_cast<FType*>(Allocator.PushBytes(sizeof(FType) * Elements.Num(), alignof(FType)));
	FMemory::Memcpy(StoredElements, Elements.GetData(), sizeof(FType) * Elements.Num());

	int32* FirstLeafComponents = reinterpret_cast<int32*>(Allocator.PushBytes(sizeof(int32) * Elements.Num(), alignof(int32)));
	FTupleType* TupleType = new (Allocator.PushBytes(sizeof(FTupleType), alignof(FTupleType))) FTupleType{
		.Elements = TConstArrayView<FType>{ StoredElements, Elements.Num() },
		.FirstLeafComponents = TConstArrayView<int32>{ FirstLeafComponents, Elements.Num() },
	};

	// Lay out the leaf components of the elements in order, nested aggregates and tuples contributing their own leaf
	// components.
	for (int32 Index = 0; Index < Elements.Num(); ++Index)
	{
		FirstLeafComponents[Index] = TupleType->NumLeafComponents;
		TupleType->NumLeafComponents += TupleType->GetElementNumLeafComponents(Index);
	}
	checkf(TupleType->NumLeafComponents <= MaxLeafComponentsPerValue, TEXT("Tuple type has %d leaf components, more than the %d a component mask holds."), TupleType->NumLeafComponents, MaxLeafComponentsPerValue);
	TupleTypes.AddByHash(KeyHash, TupleType);
	return TupleType;
}

void FModule::AddError(UMaterialExpression* Source, FString Message, uint32 ReportIndex)
{
	Errors.Push({ Source, MoveTemp(Message), ReportIndex });
}

void FModule::SortErrors()
{
	Errors.StableSort([](const FError& A, const FError& B)
	{
		return A.ReportIndex != B.ReportIndex ? A.ReportIndex < B.ReportIndex : A.Message.Compare(B.Message, ESearchCase::CaseSensitive) < 0;
	});
}

int32 FModule::FindOrAddParameterCollection(UMaterialParameterCollection* ParameterCollection)
{
	int32 CollectionIndex = ParameterCollections.Find(ParameterCollection);

	if (CollectionIndex == INDEX_NONE)
	{
		if (ParameterCollections.Num() >= MaxNumParameterCollectionsPerMaterial)
		{
			return INDEX_NONE;
		}
		else
		{
			ParameterCollections.Add(ParameterCollection);
			CollectionIndex = ParameterCollections.Num() - 1;
		}
	}

	return CollectionIndex;
}

void FModule::AddFunctionHLSL(const MIR::FFunctionHLSL* Function)
{
	FunctionHLSLs.Add(Function);
}

void FModule::AddIntegerEnvironmentDefine(FName Name, int32 Value)
{
	for (TPair<FName, int32>& Existing : IntegerEnvironmentDefines)
	{
		if (Existing.Key == Name)
		{
			Existing.Value = Value;
			return;
		}
	}
	IntegerEnvironmentDefines.Emplace(Name, Value);
}

void FModule::AddShadingModel(EMaterialShadingModel InShadingModel)
{
	ShadingModelsFromCompilation.AddShadingModel(InShadingModel);

	// Platforms without per-pixel shading model support compile a single permutation, so keep only one model.
	if (!AllowPerPixelShadingModels(ShaderPlatform) && ShadingModelsFromCompilation.CountShadingModels() > 1)
	{
		ShadingModelsFromCompilation = ShadingModelsFromCompilation.GetFirstShadingModel();
	}
}

bool FModule::IsMaterialPropertyUsed(EMaterialProperty InProperty) const
{
	return PropertyValues[InProperty] && !PropertyValues[InProperty]->EqualsConstant(FMaterialAttributeDefinitionMap::GetDefaultValue(InProperty));
}

void FModule::AddEstimatedTextureSamples(MIR::EStage Stage, int32 Count)
{
	if (Count <= 0)
	{
		return;
	}
	if (Stage == MIR::Stage_Vertex)
	{
		Statistics.EstimatedTextureSamplesVS += Count;
	}
	else if (Stage == MIR::Stage_Pixel)
	{
		Statistics.EstimatedTextureSamplesPS += Count;
	}
}


} // namespace MIR

#endif // #if WITH_EDITOR
