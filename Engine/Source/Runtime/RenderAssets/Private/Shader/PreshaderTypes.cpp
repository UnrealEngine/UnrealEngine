// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shader/PreshaderTypes.h"
#include "Shader/Preshader.h"
#include "Hash/xxhash.h"

IMPLEMENT_TYPE_LAYOUT(UE::Shader::FPreshaderData);
IMPLEMENT_TYPE_LAYOUT(UE::Shader::FPreshaderStructType);

namespace UE::Shader
{

FPreshaderType::FPreshaderType(EValueType InType) : ValueType(InType)
{
}

EValueComponentType FPreshaderType::GetComponentType(int32 Index) const
{
	const FValueTypeDescription& TypeDesc = GetValueTypeDescription(ValueType);
	return (Index >= 0 && Index < TypeDesc.NumComponents) ? TypeDesc.ComponentType : EValueComponentType::Void;
}

void FPreshaderStack::PushValue(const FValue& InValue)
{
	check(InValue.Component.Num() == InValue.Type.GetNumComponents());
	Values.Emplace(InValue.Type);
	Components.Append(InValue.Component);
}

void FPreshaderStack::PushValue(const FPreshaderValue& InValue)
{
	check(InValue.Component.Num() == InValue.Type.GetNumComponents());
	Values.Add(InValue.Type);
	Components.Append(InValue.Component.GetData(), InValue.Component.Num());
}

void FPreshaderStack::PushValue(const FPreshaderType& InType, TArrayView<const FValueComponent> InComponents)
{
	check(InComponents.Num() == InType.GetNumComponents());
	Values.Add(InType);
	Components.Append(InComponents.GetData(), InComponents.Num());
}

TArrayView<FValueComponent> FPreshaderStack::PushEmptyValue(const FPreshaderType& InType)
{
	Values.Add(InType);
	const int32 NumComponents = InType.GetNumComponents();
	const int32 ComponentIndex = Components.AddZeroed(NumComponents);
	return MakeArrayView(Components.GetData() + ComponentIndex, NumComponents);
}

FValueComponent* FPreshaderStack::PushEmptyValue(EValueType InType, int32 NumComponents)
{
	Values.Add(InType);
	checkSlow(NumComponents == Values.Last().GetNumComponents());
	const int32 ComponentIndex = Components.AddZeroed(NumComponents);
	return Components.GetData() + ComponentIndex;
}

FPreshaderValue FPreshaderStack::PopValue()
{
	FPreshaderValue Value;
	Value.Type = Values.Pop(EAllowShrinking::No);

	const int32 NumComponents = Value.Type.GetNumComponents();
	const int32 ComponentIndex = Components.Num() - NumComponents;

	Value.Component = MakeArrayView(Components.GetData() + ComponentIndex, NumComponents);
	Components.RemoveAt(ComponentIndex, NumComponents, EAllowShrinking::No);

	return Value;
}

void FPreshaderStack::PopResult(FPreshaderValue& OutValue)
{
	if (Values.Num() > 0)
	{
		check(Values.Num() == 1);
		check(Values[0].GetNumComponents() == Components.Num());

		OutValue.Type = Values[0];
		OutValue.Component = Components;

		// Call Reset instead of Empty, so it doesn't change the memory allocation
		Values.Reset();
		Components.Reset();
	}
}

FPreshaderValue FPreshaderStack::PeekValue(int32 Offset)
{
	FPreshaderValue Value;
	Value.Type = Values.Last(Offset);

	int32 OffsetComponents = 0;
	for (int32 OffsetIndex = 0; OffsetIndex < Offset; OffsetIndex++)
	{
		OffsetComponents += Values.Last(OffsetIndex).GetNumComponents();
	}

	const int32 NumComponents = Value.Type.GetNumComponents();
	const int32 ComponentIndex = Components.Num() - NumComponents - OffsetComponents;
	check(ComponentIndex >= 0);
	Value.Component = MakeArrayView(Components.GetData() + ComponentIndex, NumComponents);
	return Value;
}

FValue FPreshaderValue::AsShaderValue(const FStructTypeRegistry* TypeRegistry) const
{
	FValue Result;
	Result.Type = Type.ValueType;
	Result.Component.Append(Component.GetData(), Component.Num());
	return Result;
}

FPreshaderDataContext::FPreshaderDataContext(const FPreshaderData& InData, TArrayView<float> InResultsBuffer)
	: Ptr(InData.Data.GetData())
	, EndPtr(Ptr + InData.Data.Num())
	, Names(InData.Names)
	, ResultsBuffer(InResultsBuffer)
{}

FPreshaderDataContext::FPreshaderDataContext(const FPreshaderDataContext& InContext, uint32 InOffset, uint32 InSize)
	: Ptr(InContext.Ptr + InOffset)
	, EndPtr(Ptr + InSize)
	, Names(InContext.Names)
{
	// Preshader2 doesn't include individual preshaders, just a single bytecode stream, so this function shouldn't be called on those.
	check(InContext.IsPreshader2() == false);
}

void FPreshaderData::AppendHash(FXxHash64Builder& OutHasher) const
{
	OutHasher.Update(&bPreshader2, sizeof(bPreshader2));
	OutHasher.Update(Names.GetData(), Names.Num() * Names.GetTypeSize());
	OutHasher.Update(Data.GetData(), Data.Num() * Data.GetTypeSize());
}

} // namespace UE::Shader
