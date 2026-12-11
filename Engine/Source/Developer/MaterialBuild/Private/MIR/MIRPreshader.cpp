// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MIR/MIRPreshader.h"

#include "Containers/StaticArray.h"
#include "MIR/MIRModule.h"
#include "MIR/MIRUniforms.h"
#include "MIR/MIRValueMap.h"
#include "Shader/Preshader2Build.h"

#if WITH_EDITOR

namespace MIR {

// Checks if the composite is a subset of another vector, and could be aliased.  Returns index of component
// where the alias starts in the alias source vector, or INDEX_NONE if not an alias.  For example, if a
// Composite pointed to subscripts 1 and 2 of another vector (yz components), it would return "1".
// Sets OutAlias to the underlying vector.
static int32 CompositeIsAlias(MIR::FComposite* Composite, MIR::FValue*& OutAlias)
{
	TConstArrayView<MIR::FValue*> Components = Composite->GetComponents();
	int32 FirstSubscript = INDEX_NONE;
	MIR::FValue* FirstArg = nullptr;
	OutAlias = nullptr;

	for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
	{
		if (MIR::FSubscript* Subscript = Components[ComponentIndex]->As<MIR::FSubscript>())
		{
			if (ComponentIndex == 0)
			{
				FirstSubscript = Subscript->Index;
				FirstArg = Subscript->Arg;
			}
			else if (Subscript->Index != FirstSubscript + ComponentIndex || Subscript->Arg != FirstArg)
			{
				return INDEX_NONE;
			}
		}
		else
		{
			return INDEX_NONE;
		}
	}

	OutAlias = FirstArg;
	return FirstSubscript;
}

// Copy a scalar constant to output location.
static void CopyConstant(const MIR::FConstant* Constant, uint32* OutData)
{
	if (Constant->Type.AsPrimitive()->ScalarKind == MIR::EScalarKind::Double)
	{
		FMemory::Memcpy(OutData, &Constant->Integer, 8);
	}
	else if (Constant->Type.AsPrimitive()->ScalarKind == MIR::EScalarKind::Boolean)
	{
		// Only the bool member of the union is set, so the remaining bytes aren't meaningful.  Predicates must be exactly 0 or 1.
		OutData[0] = Constant->Boolean ? 1u : 0u;
	}
	else
	{
		FMemory::Memcpy(OutData, &Constant->Integer, 4);
	}
}

// Copy all the components of a composite or scalar value to the output array.
// Returns true if the constant has all components the same, and has been returned as a scalar.
static bool UnpackConstantValue(const MIR::FValue* Value, TArray<uint32, TFixedAllocator<8>>& OutData)
{
	int32 WordsPerComponent = Value->Type.AsPrimitive()->ScalarKind == MIR::EScalarKind::Double ? 2 : 1;

	if (const MIR::FConstant* Constant = Value->As<MIR::FConstant>())
	{
		OutData.SetNumUninitialized(WordsPerComponent);
		CopyConstant(Constant, OutData.GetData());
		return true;
	}
	else if (const MIR::FComposite* Composite = Value->As<MIR::FComposite>())
	{
		TConstArrayView<MIR::FValue*> Components = Composite->GetComponents();

		if (Composite->IsSplat())
		{
			// By design, we leave zero for child components that aren't constants (rather than say an error).
			// This is so constants can be generated for an output with some elements constant, and some requiring
			// evaluation, with the evaluation to happen in place after the constant members have been filled in.
			OutData.SetNumZeroed(WordsPerComponent);
			if ((Constant = Components[0]->As<MIR::FConstant>()))
			{
				CopyConstant(Constant, OutData.GetData());
			}
			return true;
		}
		else
		{
			OutData.SetNumZeroed(Components.Num() * WordsPerComponent);
			for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
			{
				if ((Constant = Components[ComponentIndex]->As<MIR::FConstant>()))
				{
					CopyConstant(Constant, &OutData[ComponentIndex * WordsPerComponent]);
				}
			}
			return false;
		}
	}
	else
	{
		// Return a scalar zero...
		OutData.SetNumZeroed(WordsPerComponent);
		return true;
	}
}

// Expands a scalar constant to a vector constant with NumComponents.
static void ExpandScalarConstant(int32 NumComponents, TArray<uint32, TFixedAllocator<8>>& InoutData)
{
	if (InoutData.Num() == 1)
	{
		InoutData.SetNum(NumComponents);
		for (int32 ComponentIndex = 1; ComponentIndex < NumComponents; ComponentIndex++)
		{
			InoutData[ComponentIndex] = InoutData[0];
		}
	}
	else
	{
		// Should be a double type, need to copy pairs of data elements
		check(InoutData.Num() == 2);

		InoutData.SetNum(NumComponents * 2);
		for (int32 ComponentIndex = 1; ComponentIndex < NumComponents; ComponentIndex++)
		{
			InoutData[ComponentIndex * 2 + 0] = InoutData[0];
			InoutData[ComponentIndex * 2 + 1] = InoutData[1];
		}
	}
}

// Operators evaluated on predicates by EmitPredicateOperator.
static bool IsPredicateOperator(MIR::EOperator Op)
{
	switch (Op)
	{
		case MIR::UO_Not:
		case MIR::BO_And:
		case MIR::BO_Or:
		case MIR::BO_Equals:
		case MIR::BO_NotEquals:
		case MIR::BO_GreaterThan:
		case MIR::BO_GreaterThanOrEquals:
		case MIR::BO_LessThan:
		case MIR::BO_LessThanOrEquals:
		case MIR::TO_Select:
			return true;
		default:
			return false;
	}
}

// The opcode evaluating the operator, with divisions picking the variant that matches its divisor clamping.
static EPreshader2Opcode GetOperatorOpcode(const MIR::FOperator* Operator)
{
	const EPreshader2Opcode Opcode = MIR::ToPreshader2Opcode(Operator->Op);
	if (Operator->HasFlags(MIR::EValueFlags::ClampDivisor))
	{
		return Opcode;
	}
	switch (Opcode)
	{
		case EPreshader2Opcode::Reciprocal: return EPreshader2Opcode::ReciprocalUnclamped;
		case EPreshader2Opcode::Divide: return EPreshader2Opcode::DivideUnclamped;
		case EPreshader2Opcode::Fmod: return EPreshader2Opcode::FmodUnclamped;
		default: return Opcode;
	}
}

void FPreshaderEmitter::AddValueUse(const MIR::FValue* Source, const MIR::FValue* Dest)
{
	// If source isn't a preshader (meaning its a constant), we don't care about uses.  Also ignore nullptr
	// for Source, to handle passing a null BArg for a unary operator, without needing the caller to check.
	if (!Source || !Source->Analysis_PreshaderOffset)
	{
		return;
	}

	// Dest must be a preshader.
	check(Dest->Analysis_PreshaderOffset);

	AddValueUse(Source->Analysis_PreshaderOffset, Dest->Analysis_PreshaderOffset);
}

void FPreshaderEmitter::AddValueUse(int32 SourceIndex, int32 DestIndex)
{
	check(SourceIndex && DestIndex);

	// If source is an alias, we want the use to be on the underlying value.  There can be a chain of aliases
	// for the case of a composite that's a scalar alias of a subscript that's also an alias.
	while (const MIR::FValue* Alias = ValueInfos[SourceIndex].Alias)
	{
		SourceIndex = Alias->Analysis_PreshaderOffset;
		check(SourceIndex);
	}

	FValueInfo& SourceInfo = ValueInfos[SourceIndex];
	FValueInfo& DestInfo = ValueInfos[DestIndex];

	// AddUnique, so multiple uses of the same source value by a single destination still only count as one use.
	DestInfo.Uses.AddUnique((uint16)SourceIndex);

	if (!SourceInfo.FirstUsedBy)
	{
		SourceInfo.FirstUsedBy = (uint16)DestIndex;
	}
	SourceInfo.LastUsedBy = (uint16)DestIndex;
	SourceInfo.UsedByCount++;
}

MIR::FValue* FPreshaderEmitter::NewDummyValue(MIR::FType Type)
{
	MIR::FValue* DummyValue = new MIR::FValue;
	FMemory::Memzero(DummyValue, sizeof(MIR::FValue));
	DummyConstantValues.Add(DummyValue);

	DummyValue->Type = Type;
	return DummyValue;
}

uint16 FPreshaderEmitter::EmitUnpackedBool(int32 ParameterIndex)
{
	check(ValueInfos[ParameterIndex].bPackedBool);

	if (!ValueInfos[ParameterIndex].UnpackedBool)
	{
		MIR::FValue* Parameter = ValueInfos[ParameterIndex].Value;
		int32 PredicateIndex = AddValueInfo(NewDummyValue(Parameter->Type));
		ValueInfos[ParameterIndex].UnpackedBool = (uint16)PredicateIndex;

		UE::Preshader2::EmitUnpackBoolOp(Data, (uint8)Parameter->Type.GetPrimitive().NumComponents(), (uint16)PredicateIndex, (uint16)ParameterIndex);
		AddValueUse(ParameterIndex, PredicateIndex);
	}
	return ValueInfos[ParameterIndex].UnpackedBool;
}

void FPreshaderEmitter::GetSourceRegister(MIR::FValue* Value, uint16& OutRegister, int16& OutAliasOffset)
{
	int32 Index = Value->Analysis_PreshaderOffset;
	check(Index);

	OutRegister = (uint16)Index;
	OutAliasOffset = 0;

	// Values aliasing a bool parameter, directly or through a chain of aliases, read its predicate register.
	int32 RootIndex = Index;
	while (const MIR::FValue* Alias = ValueInfos[RootIndex].Alias)
	{
		RootIndex = Alias->Analysis_PreshaderOffset;
		check(RootIndex);
	}

	if (ValueInfos[RootIndex].bPackedBool)
	{
		// Bool parameters are scalars, so an alias of one is a scalar splat or reads component zero.
		check(RootIndex == Index || ValueInfos[Index].AliasOffset <= 0);
		OutAliasOffset = RootIndex == Index ? 0 : ValueInfos[Index].AliasOffset;
		OutRegister = EmitUnpackedBool(RootIndex);
	}
}

FPreshaderEmitter::FOperand FPreshaderEmitter::PrepareOperand(MIR::FValue* Arg, int32 NumComponents)
{
	FOperand Operand;

	if (!Arg->Analysis_PreshaderOffset)
	{
		// Constants are loaded into a register, as predicate ops have no inline constant variants.  Uniform values (scalar or splat) are
		// loaded as a single component and broadcast.
		check(Arg->IsConstant());

		TArray<uint32, TFixedAllocator<8>> ConstantData;
		bool bIsScalar = UnpackConstantValue(Arg, ConstantData);
		EPreshader2Type Preshader2Type = ToPreshader2Type(Arg->Type.GetPrimitive().ScalarKind);

		MIR::FValue* DummyConstant = EmitDummyConstant(Arg, Preshader2Type, bIsScalar ? 1 : NumComponents);
		Operand.Register = (uint16)DummyConstant->Analysis_PreshaderOffset;
		Operand.bScalar = bIsScalar && NumComponents > 1;
		return Operand;
	}

	int16 AliasOffset;
	GetSourceRegister(Arg, Operand.Register, AliasOffset);
	Operand.bScalar = ValueIsScalarAlias(Arg);
	return Operand;
}

void FPreshaderEmitter::EmitPredicateOperator(MIR::FOperator* Operator)
{
	MIR::FValue* Args[3] = { Operator->AArg, Operator->BArg, Operator->CArg };
	const int32 NumArgs = MIR::GetOperatorArity(Operator->Op);
	const int32 NumComponents = Operator->Type.GetPrimitive().NumComponents();

	// Inputs (deferred composites, constants and unpacked bool parameters) must have entries before the operator's own entry, so every
	// source has a lower index than its consumers.
	FOperand Operands[3];
	for (int32 ArgIndex = 0; ArgIndex < NumArgs; ArgIndex++)
	{
		MIR::FValue* Arg = Args[ArgIndex];
		if (!Arg->Analysis_PreshaderOffset && !Arg->IsConstant() && Arg->IsA(MIR::VK_Composite))
		{
			EmitComposite(Arg->As<MIR::FComposite>());
		}
		Operands[ArgIndex] = PrepareOperand(Arg, NumComponents);
	}

	int32 PreshaderIndex = AddValueInfo(Operator);
	for (int32 ArgIndex = 0; ArgIndex < NumArgs; ArgIndex++)
	{
		AddValueUse(Operands[ArgIndex].Register, PreshaderIndex);
	}

	EPreshader2Opcode Opcode = ToPreshader2Opcode(Operator->Op);
	check(Opcode != EPreshader2Opcode::Invalid);

	if (Opcode == EPreshader2Opcode::Select)
	{
		UE::Preshader2::EmitSelectOp(Data, ToPreshader2Type(Operator->Type.GetPrimitive().ScalarKind), (uint8)NumComponents, (uint16)PreshaderIndex,
			Operands[0].Register, Operands[1].Register, Operands[2].Register, Operands[0].bScalar, Operands[1].bScalar, Operands[2].bScalar);
	}
	else if (Opcode >= EPreshader2Opcode::CompareFirst && Opcode <= EPreshader2Opcode::CompareLast)
	{
		// Preshader2 has no greater than opcodes, so A > B is emitted as B < A.
		if (Operator->Op == MIR::BO_GreaterThan || Operator->Op == MIR::BO_GreaterThanOrEquals)
		{
			Swap(Operands[0], Operands[1]);
		}
		UE::Preshader2::EmitCompareOp(Data, Opcode, ToPreshader2Type(Operator->AArg->Type.GetPrimitive().ScalarKind), (uint8)NumComponents, (uint16)PreshaderIndex,
			Operands[0].Register, Operands[1].Register, Operands[0].bScalar, Operands[1].bScalar);
	}
	else
	{
		UE::Preshader2::EmitLogicalOp(Data, Opcode, (uint8)NumComponents, (uint16)PreshaderIndex, Operands[0].Register, Operands[1].Register, Operands[0].bScalar, Operands[1].bScalar);
	}
}

void FPreshaderEmitter::EmitPackedBoolOutput(MIR::FValue* Value)
{
	if (!Value->Type.IsBoolean() || !Value->Analysis_PreshaderOffset)
	{
		return;
	}

	// Aliases read from their underlying value's packed location, which needs to be allocated as an output too.
	int32 RootIndex = Value->Analysis_PreshaderOffset;
	while (const MIR::FValue* Alias = ValueInfos[RootIndex].Alias)
	{
		RootIndex = Alias->Analysis_PreshaderOffset;
		check(RootIndex);
	}

	// Parameters already live in a packed location.
	if (ValueInfos[RootIndex].bPackedBool || ValueInfos[RootIndex].PackedBool)
	{
		return;
	}

	MIR::FValue* RootValue = ValueInfos[RootIndex].Value;
	RootValue->SetFlags(MIR::EValueFlags::PreshaderOut);

	int32 PackedIndex = ValueInfos.AddDefaulted();
	ValueInfos[PackedIndex].bPackedBool = true;
	ValueInfos[RootIndex].PackedBool = (uint16)PackedIndex;

	UE::Preshader2::EmitPackBoolOp(Data, (uint8)RootValue->Type.GetPrimitive().NumComponents(), (uint16)PackedIndex, (uint16)RootIndex);
	AddValueUse(RootIndex, PackedIndex);
}

// Explicitly emit a primitive composite that's any combination of preshader values and constants as a full preshader value.
void FPreshaderEmitter::EmitComposite(MIR::FComposite* Composite)
{
	TConstArrayView<MIR::FValue*> Components = Composite->GetComponents();

	// Resolve component source registers first, as bool parameter components emit UnpackBool, which must precede the composite's entry.
	TArray<uint16, TFixedAllocator<4>> ComponentRegisters;
	TArray<int16, TFixedAllocator<4>> ComponentAliasOffsets;
	ComponentRegisters.SetNumZeroed(Components.Num());
	ComponentAliasOffsets.SetNumZeroed(Components.Num());
	for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
	{
		if (Components[ComponentIndex]->Analysis_PreshaderOffset)
		{
			GetSourceRegister(Components[ComponentIndex], ComponentRegisters[ComponentIndex], ComponentAliasOffsets[ComponentIndex]);
		}
	}

	int32 PreshaderIndex = AddValueInfo(Composite);

	MIR::FPrimitive PrimitiveType = *Composite->Type.AsPrimitive();
	EPreshader2Type Preshader2Type = ToPreshader2Type(PrimitiveType.ScalarKind);

	int32 FirstConstantIndex = INDEX_NONE;
	int32 LastConstantIndex = INDEX_NONE;

	for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
	{
		if (Components[ComponentIndex]->IsA(MIR::VK_Constant))
		{
			if (FirstConstantIndex == INDEX_NONE)
			{
				FirstConstantIndex = ComponentIndex;
			}
			LastConstantIndex = ComponentIndex;
		}
	}

	if (FirstConstantIndex != INDEX_NONE)
	{
		TArray<uint32, TFixedAllocator<8>> ConstantData;
		bool bIsScalar = UnpackConstantValue(Composite, ConstantData);

		// The standalone constant op doesn't support scalars, unlike the binary constant ops.
		if (bIsScalar)
		{
			ExpandScalarConstant(Components.Num(), ConstantData);
		}

		if (FirstConstantIndex == 0)
		{
			UE::Preshader2::EmitConstantOp(Data, Preshader2Type, LastConstantIndex - FirstConstantIndex + 1, PreshaderIndex, &ConstantData[0]);
		}
		else
		{
			// We need to create an aliased location to write this constant to, as we are starting at an offset.  This alias
			// doesn't correspond to any value -- Value is left NULL in FValueInfo.
			int32 AliasIndex = ValueInfos.AddDefaulted();
			FPreshaderEmitter::FValueInfo& AliasInfo = ValueInfos[AliasIndex];
			AliasInfo.Alias = Composite;
			AliasInfo.AliasOffset = FirstConstantIndex;

			UE::Preshader2::EmitConstantOp(Data, Preshader2Type, LastConstantIndex - FirstConstantIndex + 1, AliasIndex,
				&ConstantData[FirstConstantIndex * (Preshader2Type == EPreshader2Type::Double ? 2 : 1)]);
		}
	}

	// Now we can handle the moves.  Moves only support contiguous output, so potentially we need to emit multiple moves,
	// but in practice, where there is a mix of constants and moves, the moves will usually be contiguous (for example,
	// appending a one constant to XYZ to make a homogenous vector).
	TArray<uint16, TFixedAllocator<4>> SourceRegisters;
	TArray<uint8, TFixedAllocator<4>> SourceComponents;
	int32 ComponentStart = 0;

	for (int32 ComponentIndex = 0; ComponentIndex < Components.Num(); ComponentIndex++)
	{
		if (Components[ComponentIndex]->Analysis_PreshaderOffset)
		{
			AddValueUse(ComponentRegisters[ComponentIndex], PreshaderIndex);

			// Track the start of our run of values we need to move
			if (SourceRegisters.IsEmpty())
			{
				ComponentStart = ComponentIndex;
			}

			FPreshaderEmitter::FValueInfo& ComponentInfo = ValueInfos[Components[ComponentIndex]->Analysis_PreshaderOffset];
			if (ComponentRegisters[ComponentIndex] != Components[ComponentIndex]->Analysis_PreshaderOffset)
			{
				// Bool parameter read through its predicate register.  A scalar splat alias reads component zero.
				SourceRegisters.Add(ComponentRegisters[ComponentIndex]);
				SourceComponents.Add((uint8)FMath::Max(ComponentAliasOffsets[ComponentIndex], (int16)0));
			}
			else if (ComponentInfo.Alias)
			{
				SourceRegisters.Add(ComponentInfo.Alias->Analysis_PreshaderOffset);
				SourceComponents.Add(ComponentInfo.AliasOffset);
			}
			else
			{
				SourceRegisters.Add(ComponentInfo.Value->Analysis_PreshaderOffset);
				SourceComponents.Add(0);
			}
		}

		// If this is the last element, or the current element is not a preshader (implying its a constant), emit what we have so far.
		if (ComponentIndex == Components.Num() - 1 || !Components[ComponentIndex]->Analysis_PreshaderOffset)
		{
			if (!SourceRegisters.IsEmpty())
			{
				UE::Preshader2::EmitMoveOpForFixup(Data, Preshader2Type, Composite->Analysis_PreshaderOffset, ComponentStart, SourceRegisters, SourceComponents);
				SourceRegisters.Empty();
				SourceComponents.Empty();
			}
		}
	}
}

// Emit SourceConstant to Destination.
MIR::FValue* FPreshaderEmitter::EmitConstant(const MIR::FValue* SourceConstant, EPreshader2Type Preshader2Type, MIR::FValue* Destination)
{
	check(Destination->Analysis_PreshaderOffset && !SourceConstant->Analysis_PreshaderOffset);

	int32 NumComponents = Destination->Type.AsPrimitive()->NumComponents();

	TArray<uint32, TFixedAllocator<8>> SourceData;
	bool bIsScalar = UnpackConstantValue(SourceConstant, SourceData);

	// Constant op doesn't support scalars, so expand it to the number of output value components
	if (bIsScalar)
	{
		ExpandScalarConstant(NumComponents, SourceData);
	}

	// Emit the resulting constant data at Destination
	UE::Preshader2::EmitConstantOp(Data, Preshader2Type, NumComponents, Destination->Analysis_PreshaderOffset, &SourceData[0]);

	return Destination;
}

// Generates a new dummy constant for SourceConstant, which we can give a buffer location to, as constants
// in the main MIR tree by design don't support preshader locations.  The only current example is a constant
// to be passed to the Dot operation, where storing the constant in place in the output isn't possible, since
// the output of Dot is a smaller dimension than the input.  Allocated values are added to the
// DummyConstantValues indirect array, so they will get automatically freed when the emitter gets deleted.
MIR::FValue* FPreshaderEmitter::EmitDummyConstant(const MIR::FValue* SourceConstant, EPreshader2Type Preshader2Type, int32 NumComponents)
{
	MIR::FValue* DummyConstant = NewDummyValue(MIR::FType::MakeVector(SourceConstant->Type.AsPrimitive()->ScalarKind, NumComponents));

	int32 PreshaderIndex = AddValueInfo(DummyConstant);

	TArray<uint32, TFixedAllocator<8>> SourceData;
	bool bIsScalar = UnpackConstantValue(SourceConstant, SourceData);

	// Make sure the source constant is either a scalar (to be expanded below), or that the number of its components matches.
	// If the number of components doesn't match, it implies a bug, and we don't want to read past the end of SourceData.
	check(bIsScalar || SourceConstant->Type.AsPrimitive()->NumComponents() == NumComponents);

	// Constant op doesn't support scalars, so expand it to the number of output value components
	if (bIsScalar)
	{
		ExpandScalarConstant(NumComponents, SourceData);
	}

	// Emit the resulting constant data
	UE::Preshader2::EmitConstantOp(Data, Preshader2Type, NumComponents, PreshaderIndex, &SourceData[0]);

	return DummyConstant;
}

void FPreshaderEmitter::EmitValue(MIR::FValue* Value)
{
	// FPrimitiveUniformRef will already have Analysis_PreshaderOffset set during module analysis, so we can ignore it here.
	if (Value->Analysis_PreshaderOffset)
	{
		return;
	}

	if (MIR::FSubscript* Subscript = Value->As<MIR::FSubscript>())
	{
		// Subscripts are always aliases of components of the underlying value, and don't generate opcodes.
		FPreshaderEmitter::FValueInfo& ValueInfo = AddValueInfo_GetRef(Value);
		ValueInfo.Alias = Subscript->Arg;
		ValueInfo.AliasOffset = Subscript->Index;
	}
	else if (MIR::FComposite* Composite = Value->As<MIR::FComposite>())
	{
		// Trivial swizzles (consecutive subscripts of the same underlying value) can be aliases.
		MIR::FValue* Alias;
		int32 AliasOffset = CompositeIsAlias(Composite, Alias);
		if (AliasOffset != INDEX_NONE)
		{
			FPreshaderEmitter::FValueInfo& ValueInfo = AddValueInfo_GetRef(Value);
			ValueInfo.Alias = Alias;
			ValueInfo.AliasOffset = AliasOffset;
		}
		else
		{
			// Composites that are a copy of the same value can be aliases.
			if (Composite->IsSplat())
			{
				// In this case, AliasOffset is left as INDEX_NONE, indicating this is a Scalar alias
				FPreshaderEmitter::FValueInfo& ValueInfo = AddValueInfo_GetRef(Value);
				ValueInfo.Alias = Composite->GetComponents()[0];
			}
			else
			{
				// Non-trivial case, will be instantiated on demand later.  A lot of composites may be dead stripped
				// if they are trivial tail swizzles.
			}
		}
	}
	else if (MIR::FOperator* Operator = Value->As<MIR::FOperator>())
	{
		check(Operator->AArg);

		if (IsPredicateOperator(Operator->Op))
		{
			EmitPredicateOperator(Operator);
			return;
		}

		// Check if any composite children of this operator need to be expanded.  We defer this so we don't generate opcodes
		// if it's not actually used (common for trivial tail swizzles that have been dead stripped). Pure-constant
		// composites are not expanded here; they are emitted as HLSL literals by the GPU-side translator.
		if (!Operator->AArg->Analysis_PreshaderOffset && !Operator->AArg->IsConstant() && Operator->AArg->IsA(MIR::VK_Composite))
		{
			EmitComposite(Operator->AArg->As<MIR::FComposite>());
		}
		if (Operator->BArg && !Operator->BArg->Analysis_PreshaderOffset && !Operator->BArg->IsConstant() && Operator->BArg->IsA(MIR::VK_Composite))
		{
			EmitComposite(Operator->BArg->As<MIR::FComposite>());
		}

		// For Dot and Cross operations with a constant Arg, pre-emit the dummy constant BEFORE registering the operator itself.  
		// EmitDummyConstant adds to ValueInfos, so it must come first to preserve topological ordering: every source must have a lower preshader index than its consumers.  
		MIR::FValue* PreEmittedConstant = nullptr;
		if (Operator->BArg && (Operator->Op == MIR::BO_Dot || Operator->Op == MIR::BO_Cross))
		{
			EPreshader2Type PreshaderType = ToPreshader2Type(Operator->Type.AsPrimitive()->ScalarKind);

			// If either argument is a constant, emit it.
			if (!Operator->AArg->Analysis_PreshaderOffset)
			{
				PreEmittedConstant = EmitDummyConstant(Operator->AArg, PreshaderType, Operator->AArg->Type.AsPrimitive()->NumComponents());
			}
			else if (!Operator->BArg->Analysis_PreshaderOffset)
			{
				PreEmittedConstant = EmitDummyConstant(Operator->BArg, PreshaderType, Operator->BArg->Type.AsPrimitive()->NumComponents());
			}
		}

		// Generate preshader operator
		int32 PreshaderIndex = AddValueInfo(Value);
		FPreshaderEmitter::FValueInfo& ValueInfo = ValueInfos[PreshaderIndex];

		MIR::FPrimitive PrimitiveType = *Operator->Type.AsPrimitive();
		EPreshader2Type Preshader2Type = ToPreshader2Type(PrimitiveType.ScalarKind);

		AddValueUse(Operator->AArg, Value);
		AddValueUse(Operator->BArg, Value);

		// Length and Dot have scalar outputs for vector inputs; Normalize demotes a double/LWC input to a float output.
		// In all three cases the operator's result type doesn't describe the input the Preshader2 op consumes, so replace
		// PrimitiveType with the first arg's type.
		if (Operator->Op == MIR::UO_Length || Operator->Op == MIR::BO_Dot || Operator->Op == MIR::UO_Normalize)
		{
			PrimitiveType = *Operator->AArg->Type.AsPrimitive();
		}

		EPreshader2Opcode Opcode = GetOperatorOpcode(Operator);
		check(Opcode != EPreshader2Opcode::Invalid);

		if (MIR::IsUnaryOperator(Operator->Op))
		{
			// MIR shouldn't generate unary ops on constants, as those should be optimized out.
			check(Operator->AArg && Operator->AArg->Analysis_PreshaderOffset);

			if (ValueIsScalarAlias(Operator->AArg))
			{
				// Preshader2 unary ops don't support promoting scalars to vectors, so if this is a scalar alias, we need to expand it
				// to the destination before applying the op to it in place.  For a 3 element vector, this adds 5 bytes (2 offsets
				// plus an extra opcode), as the in-place second op only takes 1 byte.  We could eventually have MIR optimize these
				// out at emit time if we wanted to (emit the unary op on the underlying scalar, then expand it as a composite).
				TArray<uint16, TFixedAllocator<4>> SourceRegisters;
				TArray<uint8, TFixedAllocator<4>> SourceComponents;

				uint16 SourceRegister = (uint16)Operator->AArg->Analysis_PreshaderOffset;
				for (int32 ComponentIndex = 0; ComponentIndex < PrimitiveType.NumComponents(); ComponentIndex++)
				{
					SourceRegisters.Add(SourceRegister);
					SourceComponents.Add(0);
				}

				UE::Preshader2::EmitMoveOpForFixup(Data, Preshader2Type, (uint16)PreshaderIndex, 0, SourceRegisters, SourceComponents);
				UE::Preshader2::EmitUnaryOp(Data, Opcode, Preshader2Type,
					(uint8)PrimitiveType.NumComponents(),
					(uint16)PreshaderIndex,
					(uint16)PreshaderIndex);
			}
			else
			{
				UE::Preshader2::EmitUnaryOp(Data, Opcode, Preshader2Type,
					(uint8)PrimitiveType.NumComponents(),
					(uint16)PreshaderIndex,
					(uint16)Operator->AArg->Analysis_PreshaderOffset);
			}
		}
		else if (MIR::IsBinaryOperator(Operator->Op))
		{
			MIR::FValue* AArg = Operator->AArg;
			MIR::FValue* BArg = Operator->BArg;

			// MIR shouldn't generate binary ops between two constants, as those should be optimized out.
			check(AArg && BArg && (AArg->Analysis_PreshaderOffset || BArg->Analysis_PreshaderOffset));

			bool bSwapped = false;
			if (PreEmittedConstant)
			{
				// If a constant was pre-emitted for Dot or Cross, replace the corresponding Arg now.
				if (!AArg->Analysis_PreshaderOffset)
				{
					AArg = PreEmittedConstant;
				}
				else
				{
					BArg = PreEmittedConstant;
				}

				// Allow the temporary memory for the dummy constant to be reclaimed by tracking its usage.
				AddValueUse(PreEmittedConstant, Value);
			}
			else if (!AArg->Analysis_PreshaderOffset)
			{
				// If first argument is a constant, swap it to the second argument, so we can use an inline constant version of the opcode.
				// Binary const ops include opcode variants that execute the operation swapped, so we need to pass a flag indicating that.
				Swap(AArg, BArg);
				bSwapped = true;
			}

			if (BArg->Analysis_PreshaderOffset)
			{
				UE::Preshader2::EmitBinaryOp(Data, Opcode, Preshader2Type,
					(uint8)PrimitiveType.NumComponents(),
					(uint16)PreshaderIndex,
					(uint16)AArg->Analysis_PreshaderOffset,
					(uint16)BArg->Analysis_PreshaderOffset,
					ValueIsScalarAlias(AArg),
					ValueIsScalarAlias(BArg));
			}
			else
			{
				TArray<uint32, TFixedAllocator<8>> BData;
				bool bBIsScalar = UnpackConstantValue(BArg, BData);

				UE::Preshader2::EmitBinaryConstOp(Data, Opcode, Preshader2Type,
					(uint8)PrimitiveType.NumComponents(),
					(uint16)PreshaderIndex,
					(uint16)AArg->Analysis_PreshaderOffset,
					BData.GetData(),
					ValueIsScalarAlias(AArg),
					bBIsScalar,
					false,
					bSwapped);
			}
		}
		else
		{
			// TODO:  handle clamp, as min/max?
			UE_MIR_UNREACHABLE();
		}
	}
	// FPrimitiveUniformRef will already have an analysis offset defined.  Everything else shouldn't be a preshader, and
	// shouldn't reach this code path.
	else if (!Value->Analysis_PreshaderOffset)
	{
		UE_MIR_UNREACHABLE();
	}
}

// Class to handle allocation of preshader vector components.  Supports efficient search for the best fit available
// location of allocations of a given component size, using a table of bit arrays to track free space by available
// component mask.
struct FComponentAllocator
{
	// Allocate float4 buffer space
	int32 AllocateFromBuffer(int32 NumOfFloat4s)
	{
		int32 Result = AllocatedFloat4s;
		AllocatedFloat4s += NumOfFloat4s;

		if (bSequentialPadded)
		{
			// Skip the float4 following the run just allocated, so no two occupied float4s end up adjacent.
			++AllocatedFloat4s;
		}

		check(AllocatedFloat4s <= UINT16_MAX);

		CurrentFloat4 = Result + NumOfFloat4s - 1;
		return Result;
	}

	// Accessors for mask bit arrays.  Bit arrays aren't guaranteed to be sized to include the current maximum
	// number of elements -- it would be wasteful to grow all 16 mask bit arrays every time an element is added.
	// So we need to treat out of bounds bit accesses as false on read, and add storage on write as needed.
	// Sizing should be very cheap since it's a bit array with some inline storage.
	void SetIsAvailable(uint8 Mask, int32 Index)
	{
		// Ignore zero masks, these have nothing available, and we don't need overhead writing to AvailableByMask.
		if (Mask)
		{
			if (Index >= AvailableByMask[Mask].Num())
			{
				AvailableByMask[Mask].SetNum(Index + 1, false);
			}
			AvailableByMask[Mask][Index] = true;
		}

		// We still need to track which components are available at the given vector Index.
		if (Index >= AvailableComponents.Num())
		{
			AvailableComponents.SetNumZeroed(Index + 1);
		}
		AvailableComponents[Index] = Mask;
	}

	// Gets the item at the given index if available, setting the fetched item as no longer available.
	bool GetIfAvailable(uint8 Mask, int32 Index)
	{
		if (Index < AvailableByMask[Mask].Num() && AvailableByMask[Mask][Index])
		{
			AvailableByMask[Mask][Index] = false;
			return true;
		}
		else
		{
			return false;
		}
	}

	int32 FirstAvailable(uint8 Mask)
	{
		if (!bSequentialPadded)
		{
			return AvailableByMask[Mask].Find(true);
		}

		// Sequential allocation never reaches back to an earlier float4, which preserves allocation order in the slot layout.
		// Only holes in the float4 allocated most recently are candidates.
		if (CurrentFloat4 != INDEX_NONE && CurrentFloat4 < AvailableByMask[Mask].Num() && AvailableByMask[Mask][CurrentFloat4])
		{
			return CurrentFloat4;
		}
		return INDEX_NONE;
	}

	int32 NextAvailable(uint8 Mask, int32 Index)
	{
		if (bSequentialPadded)
		{
			// Sequential allocation only ever considers CurrentFloat4, which FirstAvailable has already returned.
			return INDEX_NONE;
		}

		if (Index + 1 < AvailableByMask[Mask].Num())
		{
			return AvailableByMask[Mask].FindFrom(true, Index + 1);
		}
		return INDEX_NONE;
	}

	// Given a table of mask/offset pairs that can fit the desired element size, searches for the best available
	// fit in AvailableByMask, or allocates one if that fails.
	int32 FindOrAllocateBestFit(const uint8* MaskFitTable, int32 NumWords)
	{
		int32 VectorIndex = INDEX_NONE;
		for (; MaskFitTable[0]; MaskFitTable += 2)
		{
			uint8 Mask = MaskFitTable[0];

			VectorIndex = FirstAvailable(Mask);
			if (VectorIndex != INDEX_NONE)
			{
				// Remove the item we are using from its bitvector
				AvailableByMask[Mask][VectorIndex] = false;
				break;
			}
		}

		if (VectorIndex == INDEX_NONE)
		{
			// Back up to last element in table, which is the full vector mask element.
			MaskFitTable -= 2;

			VectorIndex = AllocateFromBuffer(1);
		}

		// Remove from mask elements we are occupying.
		uint8 Mask = MaskFitTable[0];
		uint8 Offset = MaskFitTable[1];
		uint8 MaskToRemove = ((1 << NumWords) - 1) << Offset;

		// Make sure there's not a bug in our lookup table
		check((Mask & MaskToRemove) == MaskToRemove);
		Mask &= ~MaskToRemove;

		// Add the remainder of the vector to an available list.
		SetIsAvailable(Mask, VectorIndex);

		// Add the component offset to the vector's offset, to get the overall global component offset.
		return VectorIndex * 4 + Offset;
	}

	// Returns the best available offset into the preshader buffer for a float vector with the specified number of components (1-4).
	uint32 BestComponentOffset(const MIR::FPrimitive& PrimitiveType)
	{
		const uint32 NumComponents = PrimitiveType.NumComponents();
		check(NumComponents >= 1 && NumComponents <= 4);

		// Following code calculates GlobalComponentOffset.
		// GlobalComponentOffset is the i-th component in the array of float4s that make the uniform buffer.
		// For example a GlobalComponentOffset of 13 references PreshaderBuffer[3].y.
		// Attempts to find a best fit of available components from previous allocations or freed elements,
		// in order to reduce the number of allocations and thus preshader buffer memory footprint.

		if (PrimitiveType.IsDouble())
		{
			// Double values must be 8-byte aligned, so only search for offsets at the correct alignment in the word.
			static const uint8 MaskDouble1[] = {
				0b0011,0,  0b1100,2,							// Single element free, filling exact space
				0b1011,0,  0b0111,0,  0b1101,2,  0b1110,2,		// Single element free, some remaining space
				0b1111,0,  0									// Full vector4 free, plus terminator
			};
			static const uint8 MaskDouble2[] = {
				0b1111,0,  0				// Full vector4 free, plus terminator
			};

			if (NumComponents == 1)
			{
				return FindOrAllocateBestFit(MaskDouble1, NumComponents*2);
			}
			else if (NumComponents == 2)
			{
				// For 2 component double, we take up a whole word.
				return FindOrAllocateBestFit(MaskDouble2, NumComponents*2);
			}
			else
			{
				// Beyond that, we need to take up more than a float4, which need to be consecutive.
				// So this needs custom allocation logic.  Scan each available full vector, then check
				// the vector following it to see if the rest will fit.
				int32 FullVector;
				uint8 Mask = 0;

				for (FullVector = FirstAvailable(0b1111); FullVector != INDEX_NONE; FullVector = NextAvailable(0b1111, FullVector))
				{
					int32 NextVector = FullVector + 1;
					if (NextVector == AllocatedFloat4s)
					{
						// The current full vector is the last allocated element.  Allocate a new one.
						AllocateFromBuffer(1);
						Mask = 0b1111;
						break;
					}

					// For 3 elements, we can check if the next vector has its first half available
					if (NumComponents == 3)
					{
						if (GetIfAvailable(0b0011, NextVector))
						{
							Mask = 0b0011;
							break;
						}
						if (GetIfAvailable(0b0111, NextVector))
						{
							Mask = 0b0111;
							break;
						}
						if (GetIfAvailable(0b1011, NextVector))
						{
							Mask = 0b1011;
							break;
						}
					}

					// Check if the full next vector is available
					if (GetIfAvailable(0b1111, NextVector))
					{
						Mask = 0b1111;
						break;
					}
				}

				if (FullVector != INDEX_NONE)
				{
					// Mark the full vector we are using as unavailable.  Note that the next vector will already
					// have been marked as unavailable in the calls to "GetIfAvailable" above.
					AvailableByMask[0b1111][FullVector] = false;
				}
				else
				{
					// If we didn't find anything, allocate two fresh vectors
					FullVector = AllocateFromBuffer(2);
					Mask = 0b1111;
				}

				// Mark availability mask of FullVector and the following vector.
				SetIsAvailable(0, FullVector);

				if (NumComponents == 3)
				{
					SetIsAvailable(Mask & ~0b0011, FullVector + 1);
				}
				else
				{
					SetIsAvailable(0, FullVector + 1);
				}

				// And finally return the allocated offset!
				return FullVector * 4;
			}
		}
		else
		{
			// Tables storing pairs of a best fit mask, and where to put the relevant element if that mask is chosen.
			// Lookup tables are simpler than writing complex logic to iterate over possibilities in the ideal order.
			static const uint8 MaskFloat1[] = {
				0b0001,0,  0b0010,1,  0b0100,2,  0b1000,3,					// Single element free
				0b0101,0,  0b1001,0,  0b1010,1,  0b1011,3,  0b1101,0,		// Single element holes
				0b0011,0,  0b0110,1,  0b0111,0,  0b1100,2,  0b1110,1,		// Miscellaneous
				0b1111,3,  0												// Full vector4 free, plus terminator
			};
			static const uint8 MaskFloat2[] = {
				0b0011,0,  0b0110,1,  0b1100,2,								// Pair of elements free
				0b1011,0,  0b1101,2,										// Pair of elements hole
				0b0111,0,  0b1110,1,										// Miscellaneous
				0b1111,0,  0												// Full vector4 free, plus terminator
			};
			static const uint8 MaskFloat3[] = {
				0b0111,0,  0b1110,1,										// Three elements free
				0b1111,0,  0,												// Full vector4 free, plus terminator
			};
			static const uint8 MaskFloat4[] = {
				0b1111,0,  0,												// Full vector4 free, plus terminator
			};

			static const uint8* MasksFloat[4] = { MaskFloat1, MaskFloat2, MaskFloat3, MaskFloat4 };

			return FindOrAllocateBestFit(MasksFloat[NumComponents - 1], NumComponents);
		}
	}

	void FreeComponentOffset(int32 Offset, int32 NumWords)
	{
		int32 VectorIndex = Offset / 4;
		if (NumWords >= 4)
		{
			// Freeing at least a whole word -- it should be vector aligned, and we know it's not in an available list.
			check((Offset & 3) == 0);
			SetIsAvailable(0b1111, VectorIndex);

			if (NumWords > 4)
			{
				// Double type that spans words -- NumWords should be even, and thus 6 or 8
				check(NumWords == 6 || NumWords == 8);
				if (NumWords == 6)
				{
					// Remove from its existing available list if necessary.
					uint8 ExistingMask = AvailableComponents[VectorIndex + 1];
					if (ExistingMask)
					{
						AvailableByMask[ExistingMask][VectorIndex + 1] = false;
					}

					// Mark the new availability
					check(!(ExistingMask & 0b0011));
					SetIsAvailable(ExistingMask | 0b0011, VectorIndex + 1);
				}
				else
				{
					// Another whole word -- we know it's not in an available list.
					SetIsAvailable(0b1111, VectorIndex + 1);
				}
			}
		}
		else
		{
			// Remove from its existing available list if necessary
			uint8 ExistingMask = AvailableComponents[VectorIndex];
			if (ExistingMask)
			{
				AvailableByMask[ExistingMask][VectorIndex] = false;
			}

			// Mark the new availability
			uint8 FreeingMask = ((1 << NumWords) - 1) << (Offset % 4);
			check(!(ExistingMask & FreeingMask));
			SetIsAvailable(ExistingMask | FreeingMask, VectorIndex);
		}
	}

	void Reset()
	{
		for (auto& AvailableItem : AvailableByMask)
		{
			AvailableItem.Empty();
		}
		AvailableComponents.Empty();
		AllocatedFloat4s = 0;
		CurrentFloat4 = INDEX_NONE;
	}

	// Encodes available space in vectors by mask of which components are currently used.  The goal is to
	// allow efficient search for vectors with sufficient space to hold a new allocation, with minimal
	// space and dynamic allocation requirements.
	TStaticArray<TBitArray<TInlineAllocator<1>>, 16> AvailableByMask;

	// By vector offset, mask of which components are available -- used when freeing space to find which
	// AvailableByMask element to remove the item from.
	TArray<uint8> AvailableComponents;

	// Number of float4s allocated so far
	int32 AllocatedFloat4s = 0;

	// Float4 allocated most recently, or INDEX_NONE before the first allocation.
	int32 CurrentFloat4 = INDEX_NONE;

	// When false we pack each value into the lowest float4 with a large enough hole (smallest buffer).
	// When true we append in allocation order, sharing only the most recent float4, and pad one float4 after each allocation (~2x buffer).
	bool bSequentialPadded = false;

	// Offset in words for allocations from this allocator's region.
	int32 RemapOffset = 0;
};

// Allocates bool values as bits, packed 32 per uint32 component slot.  An N component bool takes N consecutive bits of one slot.
struct FBoolBitAllocator
{
	uint32 CurrentComponent = 0;
	uint32 CurrentBit = 32; // Forces allocation of first component slot on first call.

	// Returns a packed bit offset encoding: component_slot * 32 + bit_position.
	uint32 Allocate(FComponentAllocator& ComponentAllocator, uint32 NumBits)
	{
		check(NumBits >= 1 && NumBits <= 4);

		// Vectors never straddle a slot boundary, matching UnpackUniform_boolN on the GPU and parameter loading on the CPU.
		if (CurrentBit + NumBits > 32)
		{
			CurrentComponent = ComponentAllocator.BestComponentOffset(MIR::FType::MakeFloatScalar().GetPrimitive());
			CurrentBit = 0;
		}
		uint32 PackedOffset = CurrentComponent * 32 + CurrentBit;
		CurrentBit += NumBits;
		return PackedOffset;
	}
};

// Gets the primitive type for a preshader value, taking into account the uniform component counts override table.
static MIR::FPrimitive GetPrimitive(const FPreshaderEmitter* Preshader, const TArray<uint8>& UniformComponentCounts, int32 PreshaderIndex)
{
	MIR::FPrimitive Primitive = Preshader->ValueInfos[PreshaderIndex].Value->Type.GetPrimitive();

	// Component count may be overridden for uniform parameters based on what's actually used -- generate a
	if (UniformComponentCounts[PreshaderIndex] && UniformComponentCounts[PreshaderIndex] != Primitive.NumComponents())
	{
		return MIR::FType::MakeVector(Primitive.ScalarKind, UniformComponentCounts[PreshaderIndex]).GetPrimitive();
	}
	else
	{
		return Primitive;
	}
}

// Records, for each ValueInfos index, the order in which each stage's emitted shader body first references the value.
// Rank zero means no body in that stage references it.
struct FFirstUseRanks
{
	TArray<uint32> Rank[MIR::NumStages];
};

// Walks one entry point's linked instruction lists in the same order the HLSL emitter lowers them.
// It assigns the next rank to each PreshaderOut value of a uniform table the first time the walk reaches it.
struct FFirstUseWalker
{
	int32 EntryPointIndex;
	MIR::EStage Stage;
	MIR::FUniformTableId Table;
	TArray<uint32>& Rank;
	uint32& Counter;
	MIR::FValueSet Visited;

	void WalkBlock(MIR::FBlock const& Block)
	{
		for (MIR::FInstruction* Instr = Block.Instructions; Instr; Instr = Instr->GetNext(EntryPointIndex))
		{
			// Preshader instructions aren't lowered as statements: PreshaderOut values are read from the uniform
			// buffer at their reference sites, which is where they take their rank, and interior preshader values
			// never appear in the body at all.  TrivialTailSwizzle values do get a GPU-side expansion.
			if (Instr->HasFlags(MIR::EValueFlags::Preshader) && !Instr->HasFlags(MIR::EValueFlags::TrivialTailSwizzle))
			{
				continue;
			}

			// Branches nest blocks.  The emitter lowers the condition, then each arm's block and result value.
			if (MIR::FBranch const* Branch = MIR::As<MIR::FBranch>(Instr))
			{
				Visited.Add(Instr);
				WalkTree(Branch->ConditionArg);
				WalkBlock(Branch->TrueBlock[EntryPointIndex]);
				WalkTree(Branch->TrueArg);
				WalkBlock(Branch->FalseBlock[EntryPointIndex]);
				WalkTree(Branch->FalseArg);
			}
			// Switches nest a block per arm.  LowerSwitch lowers the selector, then each arm but the default by ascending use
			// index, then the default arm last.
			else if (MIR::FSwitch const* Switch = MIR::As<MIR::FSwitch>(Instr))
			{
				Visited.Add(Instr);
				WalkTree(Switch->GetSelector());
				const TConstArrayView<MIR::FValue*> SwitchUses = Switch->GetUses();
				for (int32 UseIndex = MIR::FSwitch::DefaultUseIndex + 1; UseIndex < SwitchUses.Num(); ++UseIndex)
				{
					WalkBlock(Switch->GetArmBlock(EntryPointIndex, UseIndex));
					WalkTree(SwitchUses[UseIndex]);
				}
				WalkBlock(Switch->GetArmBlock(EntryPointIndex, MIR::FSwitch::DefaultUseIndex));
				WalkTree(Switch->GetDefault());
			}
			// Loops nest their body block.  The emitter lowers the initial value and the loop header, then the body, the exit
			// condition and the next iteration value.
			else if (MIR::FLoop const* Loop = MIR::As<MIR::FLoop>(Instr))
			{
				Visited.Add(Instr);
				WalkTree(Loop->InitArg);
				WalkTree(Loop->CountArg);
				WalkBlock(Loop->BodyBlock[EntryPointIndex]);
				if (Loop->ConditionArg)
				{
					WalkTree(Loop->ConditionArg);
				}
				WalkTree(Loop->NextArg);
			}
			else
			{
				WalkTree(Instr);
			}
		}
	}

	// Ranks every PreshaderOut value in the expression tree hanging off Root in the order the emitted text
	// references them, walking operands depth first in declaration order.
	void WalkTree(MIR::FValue const* Root)
	{
		TArray<MIR::FValue const*, TInlineAllocator<32>> Stack;
		Stack.Push(Root);
		while (!Stack.IsEmpty())
		{
			MIR::FValue const* Value = Stack.Pop();

			if (Visited.Add(Value))
			{
				continue;
			}

			// A PreshaderOut value is where the emitter reads a uniform buffer slot.
			// Its operands are evaluated by the CPU-side preshader and never appear in the body, so the walk stops here.
			// Before fixup, Analysis_PreshaderOffset still holds the value's ValueInfos index.
			if (Value->Analysis_PreshaderOffset && Value->HasFlags(MIR::EValueFlags::PreshaderOut))
			{
				// The values of the other uniform tables are ranked among the ones of their own table.
				if (Value->Analysis_UniformTable() == Table)
				{
					uint32& ValueRank = Rank[Value->Analysis_PreshaderOffset];
					if (!ValueRank)
					{
						ValueRank = ++Counter;
					}
				}
				continue;
			}

			// Interior preshader values are consumed only by other preshader values, nothing GPU-side references them.
			// TrivialTailSwizzle is the exception: it expands GPU-side, so walk through to its source.
			if (Value->HasFlags(MIR::EValueFlags::Preshader) && !Value->HasFlags(MIR::EValueFlags::TrivialTailSwizzle))
			{
				continue;
			}

			// A trivial tail swizzle lowers to a swizzled read of its single underlying source, so that source's
			// slot is what the emitted text references. Its components are interior preshader Subscripts that the
			// generic descent would stop at, so resolve the source the same way ApplyTrivialTailSwizzle does:
			// a Subscript component stands for its Arg, anything else for itself, constants swizzle in for free.
			if (Value->HasFlags(MIR::EValueFlags::TrivialTailSwizzle))
			{
				if (MIR::FComposite const* Composite = Value->As<MIR::FComposite>())
				{
					for (MIR::FValue* Component : Composite->GetComponents())
					{
						if (Component && !Component->As<MIR::FConstant>())
						{
							MIR::FSubscript* ComponentAsSubscript = Component->As<MIR::FSubscript>();
							Stack.Push(ComponentAsSubscript ? ComponentAsSubscript->Arg : Component);
						}
					}
					continue;
				}
			}

			// Push operands in reverse so they pop in declaration order, matching the emitted text left to right.
			TConstArrayView<MIR::FValue*> Uses = Value->GetUsesInStage(Stage);
			for (int32 UseIndex = Uses.Num() - 1; UseIndex >= 0; UseIndex--)
			{
				if (Uses[UseIndex])
				{
					Stack.Push(Uses[UseIndex]);
				}
			}
		}
	}
};

// Computes first reference ranks of the values of a uniform table for every entry point in the module.
// Entry points are walked in module order, which matches the order the emitter generates their bodies, and ranks accumulate per stage.
static FFirstUseRanks ComputeFirstUseRanks(FPreshaderEmitter const* Preshader, MIR::FModule const* Module, MIR::FUniformTableId Table)
{
	const int32 NumValueInfos = Preshader->ValueInfos.Num();

	FFirstUseRanks Ranks;
	for (int32 StageIndex = 0; StageIndex < MIR::NumStages; StageIndex++)
	{
		Ranks.Rank[StageIndex].SetNumZeroed(NumValueInfos);
	}

	uint32 Counters[MIR::NumStages] = {};
	for (const int32 EntryPointIndex : Module->GetAnalyzedEntryPoints())
	{
		MIR::FModule::FEntryPoint const& EntryPoint = Module->GetEntryPoint(EntryPointIndex);
		FFirstUseWalker Walker{ EntryPointIndex, EntryPoint.Stage, Table, Ranks.Rank[EntryPoint.Stage], Counters[EntryPoint.Stage] };
		Walker.Visited.Reserve(*Module);
		Walker.WalkBlock(EntryPoint.RootBlock);
	}

	// The body often references a slot only through alias values (subscripts, trivial tail swizzles), and the walk
	// recorded those references under the alias's own ValueInfos index. Allocation assigns slots to alias targets
	// only, so fold each alias's rank into its final target: the earliest reference through any alias is when the
	// target's slot is first consumed.
	for (int32 PreshaderIndex = 1; PreshaderIndex < NumValueInfos; PreshaderIndex++)
	{
		MIR::FValue const* Target = Preshader->ValueInfos[PreshaderIndex].Alias;
		if (!Target)
		{
			continue;
		}

		int32 TargetIndex = Target->Analysis_PreshaderOffset;
		while (MIR::FValue const* NextTarget = Preshader->ValueInfos[TargetIndex].Alias)
		{
			TargetIndex = NextTarget->Analysis_PreshaderOffset;
		}

		for (int32 StageIndex = 0; StageIndex < MIR::NumStages; StageIndex++)
		{
			const uint32 AliasRank = Ranks.Rank[StageIndex][PreshaderIndex];
			uint32& TargetRank = Ranks.Rank[StageIndex][TargetIndex];
			if (AliasRank && (!TargetRank || AliasRank < TargetRank))
			{
				TargetRank = AliasRank;
			}
		}
	}
	return Ranks;
}

// Builds the order in which AllocatePreshaderOutInto visits ValueInfos.
static TArray<int32> MakeAllocationOrder(FFirstUseRanks const& Ranks, int32 NumValueInfos, TConstArrayView<MIR::EStage> StagePriority)
{
	TArray<int32> Order;
	Order.Reserve(NumValueInfos - 1);
	for (int32 PreshaderIndex = 1; PreshaderIndex < NumValueInfos; PreshaderIndex++)
	{
		Order.Add(PreshaderIndex);
	}

	Order.Sort([&Ranks, StagePriority](int32 IndexA, int32 IndexB)
	{
		for (MIR::EStage Stage : StagePriority)
		{
			// Rank zero (never referenced) sorts after every ranked value.
			const uint32 KeyA = Ranks.Rank[Stage][IndexA] ? Ranks.Rank[Stage][IndexA] : MAX_uint32;
			const uint32 KeyB = Ranks.Rank[Stage][IndexB] ? Ranks.Rank[Stage][IndexB] : MAX_uint32;
			if (KeyA != KeyB)
			{
				return KeyA < KeyB;
			}
		}
		return IndexA < IndexB;
	});
	return Order;
}

bool FPreshaderEmitter::PreshaderFixup(UE::Shader::FPreshaderData& PreshaderOut, MIR::FModule* Module, MIR::FUniformTableId TableId, MIR::FUniformTable& UniformTable, IFrontend* Frontend)
{
	const bool bPadded = UniformTable.Settings.bPadUniforms;
	const bool bVertexStageFirst = UniformTable.Settings.bVertexStageUniformsFirst;

	// One is added to Remap offsets during processing, so zero represents uninitialized, then subtracted after processing is finished.
	// Note: for bool scalar values, the offset is a packed bit offset (component * 32 + bit) rather than a component offset.
	TArray<uint16> Remap;
	Remap.SetNumZeroed(ValueInfos.Num());

	// For values that are uniform parameters, tracks component count overrides based on how many components of the parameter are actually used.
	TArray<uint8> UniformComponentCounts;
	UniformComponentCounts.SetNumZeroed(ValueInfos.Num());

	// Generate UniformComponentCounts (based on used components) for all primitive uniforms.  Zero indicates it's not a
	// uniform component.  We always skip the first item, which is an unused dummy.
	for (int32 PreshaderIndex = 1; PreshaderIndex < ValueInfos.Num(); PreshaderIndex++)
	{
		// Value can be null for constant aliases, which should be ignored here.
		MIR::FValue* Value = ValueInfos[PreshaderIndex].Value;
		if (!Value)
		{
			continue;
		}

		if (MIR::FPrimitiveUniformRef* Parameter = Value->As<MIR::FPrimitiveUniformRef>())
		{
			if (Parameter->Type.IsVector())
			{
				UniformComponentCounts[PreshaderIndex] = (uint8)Parameter->Analysis_NumComponents();
			}
		}
	}

	// Identify cases of output location propagation.  See comments in header for broader explanation of this optimization.
	// Scan the list of values in reverse, and identify cases where one of the inputs to a value can reuse the output
	// location of another value.
	for (int32 PreshaderIndex = ValueInfos.Num() - 1; PreshaderIndex >= 1; PreshaderIndex--)
	{
		// Value can be null for constant aliases, which should be ignored here.
		MIR::FValue* Value = ValueInfos[PreshaderIndex].Value;
		if (!Value)
		{
			continue;
		}

		MIR::FPrimitive ValuePrimitive = GetPrimitive(this, UniformComponentCounts, PreshaderIndex);

		for (uint16 UseIndex : ValueInfos[PreshaderIndex].Uses)
		{
			// Packed bool locations hold bits rather than predicates, so they can't share a location with a predicate register.
			if (ValueInfos[UseIndex].bPackedBool)
			{
				continue;
			}

			// We can reuse the output location if this is the last use, and types match.
			if (ValueInfos[UseIndex].LastUsedBy == PreshaderIndex)
			{
				if (ValuePrimitive == GetPrimitive(this, UniformComponentCounts, UseIndex))
				{
					// OutputLocation can be chained across multiple ops, so check if the destination already has an OutputLocation, and propagate that.
					uint16 DestOutputLocation = ValueInfos[PreshaderIndex].OutputLocation;
					ValueInfos[UseIndex].OutputLocation = DestOutputLocation ? DestOutputLocation : PreshaderIndex;
					break;
				}
			}
		}
	}

	TArray<int32> IndexOrder;
	IndexOrder.Reserve(ValueInfos.Num() - 1);
	for (int32 PreshaderIndex = 1; PreshaderIndex < ValueInfos.Num(); PreshaderIndex++)
	{
		IndexOrder.Add(PreshaderIndex);
	}

	// Rank PreshaderOut values by where the emitted shader body first references them. 
	// VS regions by the vertex body, and the others by the pixel body.
	// Bools stay in unsorted IndexOrder since we only need to bit pack them into shared words.
	const FFirstUseRanks FirstUseRanks = ComputeFirstUseRanks(this, Module, TableId);
	const MIR::EStage VSStagePriority[] = { MIR::Stage_Vertex, MIR::Stage_Pixel, MIR::Stage_Compute };
	const MIR::EStage PSStagePriority[] = { MIR::Stage_Pixel, MIR::Stage_Compute, MIR::Stage_Vertex };
	const TArray<int32> VSOrder = MakeAllocationOrder(FirstUseRanks, ValueInfos.Num(), VSStagePriority);
	const TArray<int32> PSOrder = MakeAllocationOrder(FirstUseRanks, ValueInfos.Num(), PSStagePriority);

	// Mixed precision splits the PreshaderOut allocation into three contiguous regions:
	//		Half-precision float4s for VS.
	//		Full-precision float4s for VS and PS/CS
	//		Half-precision float4s for PS/CS.
	//
	// Bool PreshaderOut values are always allocated from the full precision region, as they are bit-packed integers.
	// The full precision values are placed in the middle, to avoid waste that would occur if separate bool storage
	// was allocated in both VS and PS.
	FComponentAllocator OutAllocatorHalfVS;
	FComponentAllocator OutAllocatorFull;
	FComponentAllocator OutAllocatorHalfPS;
	FComponentAllocator TempAllocator;
	FBoolBitAllocator   BoolAllocator;

	// Only the GPU-visible regions can be padded.
	// Temporaries are allocated past the end of the uniform buffer and are never read by the shader.
	OutAllocatorHalfVS.bSequentialPadded = bPadded;
	OutAllocatorFull.bSequentialPadded = bPadded;
	OutAllocatorHalfPS.bSequentialPadded = bPadded;

	// Offsets are stored as uint16, and bool bit offsets (component * 32 + bit) exhaust that range first.
	bool bOffsetOverflow = false;

	// Traverses ValueInfos in the given order and allocates PreshaderOut values that meet the provided condition into the supplied region allocator.
	auto AllocatePreshaderOutInto = [&](FComponentAllocator& RegionAllocator, TConstArrayView<int32> Order, bool (*ValueCondition)(const MIR::FValue* Value))
	{
		for (int32 PreshaderIndex : Order)
		{
			FPreshaderEmitter::FValueInfo& ValueInfo = ValueInfos[PreshaderIndex];
			MIR::FValue* Value = ValueInfo.Value;

			// Value can be null for constant aliases, which should be ignored here.
			if (Value && ValueCondition(Value) && Value->HasFlags(MIR::EValueFlags::PreshaderOut) && !ValueInfo.Alias)
			{
				MIR::FPrimitive PrimitiveType = GetPrimitive(this, UniformComponentCounts, PreshaderIndex);

				// Component offset for non-bools; packed bit offset (component * 32 + bit) for bools (e.g. 132 = component 4 bit 4).
				// A computed bool is evaluated in a predicate register, and the output is its separate packed entry.
				int32 TargetIndex = PreshaderIndex;
				int32 GlobalComponentOrBitOffset;
				if (PrimitiveType.IsBoolean())
				{
					TargetIndex = ValueInfo.PackedBool ? ValueInfo.PackedBool : PreshaderIndex;
					check(ValueInfos[TargetIndex].bPackedBool);
					GlobalComponentOrBitOffset = BoolAllocator.Allocate(RegionAllocator, PrimitiveType.NumComponents()) + RegionAllocator.RemapOffset * 32;
				}
				else
				{
					GlobalComponentOrBitOffset = RegionAllocator.BestComponentOffset(PrimitiveType) + RegionAllocator.RemapOffset;
				}

				if (GlobalComponentOrBitOffset >= UINT16_MAX)
				{
					bOffsetOverflow = true;
					continue;
				}

				Remap[TargetIndex] = (uint16)GlobalComponentOrBitOffset + 1;		// Add one!

				// Each value allocated here owns a location in the output buffer, and so is one preshader output for
				// stats purposes -- the equivalent of one FMaterialUniformPreshaderHeader in the original translator.
				OutputCount++;
			}
		}
	};

	// Bool parameters only read by preshader ops still load as packed bits, which are unpacked into predicates.  They are
	// allocated next to the PreshaderOut bools rather than as temporaries, as bit offsets past the end of a large uniform
	// buffer would exceed the 16 bit range.
	auto AllocatePreshaderOnlyBoolParameters = [&]()
	{
		for (int32 PreshaderIndex = 1; PreshaderIndex < ValueInfos.Num(); PreshaderIndex++)
		{
			FPreshaderEmitter::FValueInfo& ValueInfo = ValueInfos[PreshaderIndex];
			if (Remap[PreshaderIndex] || !ValueInfo.bPackedBool || !ValueInfo.Value || !ValueInfo.Value->As<MIR::FPrimitiveUniformRef>())
			{
				continue;
			}

			MIR::FPrimitive PrimitiveType = GetPrimitive(this, UniformComponentCounts, PreshaderIndex);
			int32 GlobalBitOffset = BoolAllocator.Allocate(OutAllocatorFull, PrimitiveType.NumComponents()) + OutAllocatorFull.RemapOffset * 32;
			if (GlobalBitOffset >= UINT16_MAX)
			{
				bOffsetOverflow = true;
				continue;
			}

			Remap[PreshaderIndex] = (uint16)GlobalBitOffset + 1;		// Add one!
		}
	};

	// Allocates the primitive uniforms no value refers to from the full precision region: the ones the vertex stage reads, or the others.
	auto AllocateDeclaredUniforms = [&UniformTable, &BoolAllocator, &OutAllocatorFull](bool bReadByVertexStage)
	{
		for (MIR::FPrimitiveUniform& Uniform : UniformTable.Primitives)
		{
			if (Uniform.Ref || EnumHasAnyFlags(Uniform.Stages, MIR::EStageMask::Vertex) != bReadByVertexStage)
			{
				continue;
			}

			MIR::FPrimitive PrimitiveType = Uniform.Type.GetPrimitive();
			Uniform.NumComponents = PrimitiveType.NumComponents();
			Uniform.Location = PrimitiveType.IsBoolean()
				? BoolAllocator.Allocate(OutAllocatorFull, PrimitiveType.NumComponents()) + OutAllocatorFull.RemapOffset * 32
				: OutAllocatorFull.BestComponentOffset(PrimitiveType) + OutAllocatorFull.RemapOffset;
		}
	};

	// Allocate all PreshaderOut values first, so we know the starting offset for Preshader temporaries.
	// We don't have to worry about lifetime tracking for these, since they are permanent.
	// With bVertexStageFirst, VS-frequency outputs are allocated first so they occupy a contiguous prefix of the buffer.
	if (bVertexStageFirst)
	{
		// VS-frequency half at the beginning of the buffer.
		AllocatePreshaderOutInto(OutAllocatorHalfVS, VSOrder, [](const MIR::FValue* Value) { return Value->IsAnalyzed(MIR::Stage_Vertex) && Value->HasFlags(MIR::EValueFlags::Analysis_Half) && !Value->Type.IsBoolean(); });

		// VS-frequency full next.
		OutAllocatorFull.RemapOffset = OutAllocatorHalfVS.AllocatedFloat4s * 4;
		AllocatePreshaderOutInto(OutAllocatorFull, VSOrder, [](const MIR::FValue* Value) { return Value->IsAnalyzed(MIR::Stage_Vertex) && (!Value->HasFlags(MIR::EValueFlags::Analysis_Half) || Value->Type.IsBoolean()); });
		AllocateDeclaredUniforms(true);

		UniformTable.NumVertexStageFloat4s = OutAllocatorHalfVS.AllocatedFloat4s + OutAllocatorFull.AllocatedFloat4s;

		// PS/compute-frequency full follows VS full.  Do bools first to conserve address space, as bools use a
		// bit index which can be much larger than a word index.
		AllocatePreshaderOutInto(OutAllocatorFull, IndexOrder, [](const MIR::FValue* Value) { return !Value->IsAnalyzed(MIR::Stage_Vertex) && Value->Type.IsBoolean(); });
		AllocatePreshaderOnlyBoolParameters();
		AllocatePreshaderOutInto(OutAllocatorFull, PSOrder, [](const MIR::FValue* Value) { return !Value->IsAnalyzed(MIR::Stage_Vertex) && !Value->HasFlags(MIR::EValueFlags::Analysis_Half) && !Value->Type.IsBoolean(); });
		AllocateDeclaredUniforms(false);

		// PS/compute-frequency half is last.
		OutAllocatorHalfPS.RemapOffset = (OutAllocatorHalfVS.AllocatedFloat4s + OutAllocatorFull.AllocatedFloat4s) * 4;
		AllocatePreshaderOutInto(OutAllocatorHalfPS, PSOrder, [](const MIR::FValue* Value) { return !Value->IsAnalyzed(MIR::Stage_Vertex) && Value->HasFlags(MIR::EValueFlags::Analysis_Half) && !Value->Type.IsBoolean(); });
	}
	else
	{
		// OutAllocatorHalfVS unused in this case -- all full precision go into Full.  Do bools first to conserve
		// address space, as bools use a bit index which can be much larger than a word index.
		AllocatePreshaderOutInto(OutAllocatorFull, IndexOrder, [](const MIR::FValue* Value) { return Value->Type.IsBoolean(); });
		AllocatePreshaderOnlyBoolParameters();
		AllocatePreshaderOutInto(OutAllocatorFull, PSOrder, [](const MIR::FValue* Value) { return !Value->HasFlags(MIR::EValueFlags::Analysis_Half) && !Value->Type.IsBoolean(); });
		AllocateDeclaredUniforms(true);
		AllocateDeclaredUniforms(false);

		// Then all half precision.
		OutAllocatorHalfPS.RemapOffset = OutAllocatorFull.AllocatedFloat4s * 4;
		AllocatePreshaderOutInto(OutAllocatorHalfPS, PSOrder, [](const MIR::FValue* Value) { return Value->HasFlags(MIR::EValueFlags::Analysis_Half) && !Value->Type.IsBoolean(); });
	}

	const uint32 TotalPreshaderFloat4s = OutAllocatorHalfVS.AllocatedFloat4s + OutAllocatorFull.AllocatedFloat4s + OutAllocatorHalfPS.AllocatedFloat4s;
	if (bOffsetOverflow || TotalPreshaderFloat4s * 4 > UINT16_MAX)
	{
		Frontend->ReportError(FString::Printf(TEXT("Too many preshader uniforms (%u float4s): offsets exceed the 16 bit preshader range, which bool parameters reach first."), TotalPreshaderFloat4s), nullptr, MAX_uint32);
		return false;
	}

	UniformTable.NumFloat4s = (int32)TotalPreshaderFloat4s;

	// If there are no full precision float4s in the middle, then we can use a single array for all half elements.
	if (OutAllocatorFull.AllocatedFloat4s == 0)
	{
		// Set the head count to the combined number of allocated float4s.
		UniformTable.NumHalfHeadFloat4s = OutAllocatorHalfVS.AllocatedFloat4s + OutAllocatorHalfPS.AllocatedFloat4s;
		UniformTable.NumHalfTailFloat4s = 0;
	}
	else
	{
		UniformTable.NumHalfHeadFloat4s = OutAllocatorHalfVS.AllocatedFloat4s;
		UniformTable.NumHalfTailFloat4s = OutAllocatorHalfPS.AllocatedFloat4s;
	}

	const uint32 UniformBufferWords = TotalPreshaderFloat4s * 4;

	// Then allocate space for all uniform parameters -- these are loaded in a batch before bytecode execution, so
	// all need to start out in the temporary buffer, or in an OutputLocation already allocated as a PreshaderOut.
	// The assumption is that most preshader expressions will fall under that category, but as a potential future
	// optimization, we could allow space in the output buffer to be reused as input or temporary storage before it
	// finally gets written to as an output.  It adds complexity to the allocator for only a savings in temporary
	// space, though.
	//
	// In a large project, some categories of preshader in the original system, and their efficiency in Preshader2:
	//		45.0% parameter, with no other opcodes   -- no bytecode,   param to PreshaderOut
	//		25.6% parameter, tail swizzle            -- no bytecode,   param to PreshaderOut
	//		 4.6% parameter, unary op                -- 1 op,          param to PreshaderOut via OutputLocation
	//		 4.3% parameter, binary op with const    -- 1 op,          param to PreshaderOut via OutputLocation
	//		 3.2% parameter, 2 unary ops             -- 2 ops,         param to PreshaderOut via OutputLocation
	//		 0.9% runtime virtual texture            -- 1 op,          op to PreshaderOut
	//
	// That's 83.6% of preshaders that trivially don't require temporary space to evaluate, and many more won't.
	// Probably around 10% do, so you're looking at around 10% savings in temporary buffer space, perhaps around
	// 100 bytes for a complex shader.  The original preshader system stored temporaries on the stack, as
	// 4-element doubles, so an old preshader with just a binary op would already use 64 bytes of temporary storage.
	//
	for (int32 PreshaderIndex = 1; PreshaderIndex < ValueInfos.Num(); PreshaderIndex++)
	{
		FPreshaderEmitter::FValueInfo& ValueInfo = ValueInfos[PreshaderIndex];

		// If this already has a Remap location, it's a PreshaderOut, and can be skipped, as well as null Values.
		if (Remap[PreshaderIndex] || !ValueInfo.Value)
		{
			continue;
		}

		if (MIR::FPrimitiveUniformRef* Parameter = ValueInfo.Value->As<MIR::FPrimitiveUniformRef>())
		{
			if (ValueInfo.OutputLocation && Remap[ValueInfo.OutputLocation])
			{
				// Already allocated as a PreshaderOut OutputLocation!
				Remap[PreshaderIndex] = Remap[ValueInfo.OutputLocation];
			}
			else
			{
				// Allocate a temporary location.
				MIR::FPrimitive PrimitiveType = GetPrimitive(this, UniformComponentCounts, PreshaderIndex);

				// Bool parameters were allocated by AllocatePreshaderOnlyBoolParameters.
				check(!PrimitiveType.IsBoolean());

				int32 GlobalComponentOffset = TempAllocator.BestComponentOffset(PrimitiveType) + UniformBufferWords;
				check(GlobalComponentOffset < UINT16_MAX);

				Remap[PreshaderIndex] = (uint16)GlobalComponentOffset + 1;		// Add one!

				// Propagate the temporary location to OutputLocation, if present, so other intermediates
				// using the OutputLocation later can see it.
				if (ValueInfo.OutputLocation)
				{
					Remap[ValueInfo.OutputLocation] = Remap[PreshaderIndex];
				}
			}
		}
	}

	// Then allocate all remaining intermediate values and assign locations to aliases
	for (int32 PreshaderIndex = 1; PreshaderIndex < ValueInfos.Num(); PreshaderIndex++)
	{
		FPreshaderEmitter::FValueInfo& ValueInfo = ValueInfos[PreshaderIndex];

		// Mark temporary items as free that have encountered their last use, if allocated from the temporary buffer.
		// We do this before emitting the current item, so the current item can potentially use that space immediately.
		// Aliases are never marked used, so we can ignore those.
		if (!ValueInfo.Alias)
		{
			for (uint16 UseIndex : ValueInfos[PreshaderIndex].Uses)
			{
				// Ignore uses with an OutputLocation, as they won't become free until the last value in a chain,
				// which won't have OutputLocation set.  Packed bool locations share words with other bools, so they're never freed.
				if (ValueInfos[UseIndex].OutputLocation || ValueInfos[UseIndex].bPackedBool)
				{
					continue;
				}

				// All ValueInfos must appear topologically after values they use in the array, and so the used values should already have had their Remap set
				// in a previous loop iteration. Hitting this check implies ValueInfos were added out of dependency order in prior code.
				check(Remap[UseIndex]);

				// Temporary buffer starts at offset "UniformBufferWords".
				if ((ValueInfos[UseIndex].LastUsedBy == PreshaderIndex) && ((uint16)(Remap[UseIndex] - 1) >= UniformBufferWords))		// Subtract one!
				{
					MIR::FPrimitive UsePrimitiveType = GetPrimitive(this, UniformComponentCounts, UseIndex);
					int32 WordsPerComponent = UsePrimitiveType.IsDouble() ? 2 : 1;
					int32 NumComponents = UsePrimitiveType.NumComponents();

					TempAllocator.FreeComponentOffset(Remap[UseIndex] - 1 - UniformBufferWords, NumComponents * WordsPerComponent);		// Subtract one!
				}
			}
		}

		if (!Remap[PreshaderIndex])
		{
			// Check if there's an output location with a remap already set -- if so, pull remap from that.  The remap
			// might already exist if it's a PreshaderOut that's already been allocated above, or it's used in a chain,
			// and the first item using the OutputLocation in the chain already allocated it.
			if (ValueInfo.OutputLocation && Remap[ValueInfo.OutputLocation])
			{
				Remap[PreshaderIndex] = Remap[ValueInfo.OutputLocation];
			}
			else
			{
				int32 GlobalComponentOffset = 0;
				if (ValueInfo.Alias)
				{
					// Aliases should always appear after their dependency, and derive their offset from that.
					check(ValueInfo.Alias->Analysis_PreshaderOffset < PreshaderIndex);
					GlobalComponentOffset = Remap[ValueInfo.Alias->Analysis_PreshaderOffset] - 1 + FMath::Max(ValueInfo.AliasOffset, 0);		// Subtract one!
				}
				else
				{
					// Allocate a new offset.
					MIR::FPrimitive PrimitiveType = GetPrimitive(this, UniformComponentCounts, PreshaderIndex);
					GlobalComponentOffset = TempAllocator.BestComponentOffset(PrimitiveType) + UniformBufferWords;
				}
				check(GlobalComponentOffset < UINT16_MAX);

				Remap[PreshaderIndex] = (uint16)GlobalComponentOffset + 1;		// Add one!

				// If there's an OutputLocation corresponding to the value we just allocated, mirror the remapping
				// to the OutputLocation, so it can be picked up by all values sharing that OutputLocation.
				if (ValueInfo.OutputLocation)
				{
					Remap[ValueInfo.OutputLocation] = Remap[PreshaderIndex];
				}
			}
		}
	}

	Data.Preshader2TemporarySize = (uint16)TempAllocator.AllocatedFloat4s;

	// Subtract one from all offsets
	for (int32 PreshaderIndex = 1; PreshaderIndex < ValueInfos.Num(); PreshaderIndex++)
	{
		Remap[PreshaderIndex]--;		// Subtract one!
	}

	// Fix up preshader bytecode.
	UE::Preshader2::FixupAndCompress(PreshaderOut, Data, Remap);

	// The GPU reads bools from their packed location, so bool values backed by one (directly, through PackedBool, or as an alias) report
	// its bit offset instead of the predicate register.  Aliases appear after their targets, so a single forward pass suffices.
	TArray<int32> PackedBoolOffsets;
	PackedBoolOffsets.Init(INDEX_NONE, ValueInfos.Num());
	for (int32 PreshaderIndex = 1; PreshaderIndex < ValueInfos.Num(); PreshaderIndex++)
	{
		const FPreshaderEmitter::FValueInfo& ValueInfo = ValueInfos[PreshaderIndex];
		if (ValueInfo.bPackedBool)
		{
			PackedBoolOffsets[PreshaderIndex] = Remap[PreshaderIndex];
		}
		else if (ValueInfo.PackedBool)
		{
			PackedBoolOffsets[PreshaderIndex] = Remap[ValueInfo.PackedBool];
		}
		else if (ValueInfo.Alias && ValueInfo.Value && ValueInfo.Value->Type.IsBoolean() && PackedBoolOffsets[ValueInfo.Alias->Analysis_PreshaderOffset] != INDEX_NONE)
		{
			PackedBoolOffsets[PreshaderIndex] = PackedBoolOffsets[ValueInfo.Alias->Analysis_PreshaderOffset] + FMath::Max(ValueInfo.AliasOffset, (int16)0);
		}
	}

	// Fix up Analysis_PreshaderOffset -- needs to happen in separate loop, as the original Analysis_PreshaderOffset
	// values are used when generating the remapping.
	for (int32 PreshaderIndex = 1; PreshaderIndex < ValueInfos.Num(); PreshaderIndex++)
	{
		MIR::FValue* Value = ValueInfos[PreshaderIndex].Value;

		// One is added to this to guarantee the value is non-zero, and subtracted later when used.
		if (Value)
		{
			int32 Offset = PackedBoolOffsets[PreshaderIndex] != INDEX_NONE ? PackedBoolOffsets[PreshaderIndex] : Remap[PreshaderIndex];
			Value->Analysis_PreshaderOffset = Offset + 1;
		}
	}

	// A uniform a value refers to is located where that value is.
	for (MIR::FPrimitiveUniform& Uniform : UniformTable.Primitives)
	{
		if (const MIR::FPrimitiveUniformRef* Ref = Uniform.Ref ? Uniform.Ref->As<MIR::FPrimitiveUniformRef>() : nullptr)
		{
			Uniform.Location = Ref->Analysis_PreshaderOffset - 1;
			Uniform.NumComponents = Ref->Analysis_NumAllocatedComponents();
		}
	}

	return true;
}

} // namespace MIR

#endif  // WITH_EDITOR
