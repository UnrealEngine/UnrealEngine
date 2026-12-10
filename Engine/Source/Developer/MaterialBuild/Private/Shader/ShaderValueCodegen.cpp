// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shader/ShaderValueCodegen.h"
#include "Hash/xxhash.h"
#include "Misc/MemStackUtility.h"
#include "Misc/StringBuilder.h"

namespace UE
{
namespace Shader
{

namespace Private
{

void FormatComponent_Double(double Value, int32 NumComponents, EValueStringFormat Format, FStringBuilderBase& OutResult)
{
	if (Format == EValueStringFormat::HLSL)
	{
		OutResult.Appendf(TEXT("%0.8f"), Value);
	}
	else
	{
		// Shorter format for more components
		switch (NumComponents)
		{
		default: OutResult.Appendf(TEXT("%.2g"), Value); break;
		case 3: OutResult.Appendf(TEXT("%.3g"), Value); break;
		case 2: OutResult.Appendf(TEXT("%.3g"), Value); break;
		case 1: OutResult.Appendf(TEXT("%.4g"), Value); break;
		}
	}
}

} // namespace Private

const TCHAR* ValueComponentToString(const FValueComponent& Component, EValueComponentType Type, FStringBuilderBase& OutString)
{
	switch (Type)
	{
	case EValueComponentType::Int: OutString.Appendf(TEXT("%d"), Component.Int); break;
	case EValueComponentType::Bool: OutString.Append(Component.AsBool() ? TEXT("true") : TEXT("false")); break;
	case EValueComponentType::Float: OutString.Appendf(TEXT("%#.9gf"), Component.Float); break;
	default: checkNoEntry(); break; // TODO - double, Numeric
	}
	return OutString.ToString();
}

const TCHAR* ValueToString(const FValue& Value, EValueStringFormat Format, FStringBuilderBase& OutString)
{
	const int32 NumComponents = Value.Type.GetNumComponents();
	const TCHAR* ClosingSuffix = nullptr;

	if (Format == EValueStringFormat::HLSL)
	{
		if (Value.Type.IsStruct())
		{
			OutString.Append(TEXT("{ "));
			ClosingSuffix = TEXT(" }");
		}
		else
		{
			const FValueTypeDescription& TypeDesc = GetValueTypeDescription(Value.Type.ValueType);
			check(TypeDesc.ComponentType != EValueComponentType::Numeric);
			if (TypeDesc.ComponentType != EValueComponentType::Double)
			{
				OutString.Appendf(TEXT("%s("), TypeDesc.Name);
				ClosingSuffix = TEXT(")");
			}
		}
	}

	for (int32 Index = 0; Index < NumComponents; ++Index)
	{
		if (Index > 0)
		{
			OutString.Append(TEXT(", "));
		}
		const EValueComponentType ComponentType = Value.Type.GetComponentType(Index);
		switch (ComponentType)
		{
		case EValueComponentType::Int: OutString.Appendf(TEXT("%d"), Value.Component[Index].Int); break;
		case EValueComponentType::Bool: OutString.Append(Value.Component[Index].Bool ? TEXT("true") : TEXT("false")); break;
		case EValueComponentType::Float: Private::FormatComponent_Double((double)Value.Component[Index].Float, NumComponents, Format, OutString); break;
		case EValueComponentType::Double:
		case EValueComponentType::Numeric:
			Private::FormatComponent_Double(Value.Component[Index].Double, NumComponents, Format, OutString); break;
		default: checkNoEntry(); break;
		}
	}

	if (ClosingSuffix)
	{
		OutString.Append(ClosingSuffix);
	}

	return OutString.ToString();
}

FStructTypeRegistry::FStructTypeRegistry(FMemStackBase& InAllocator)
	: Allocator(&InAllocator)
{
}

void FStructTypeRegistry::EmitDeclarationsCode(FStringBuilderBase& OutCode) const
{
	for (const auto& It : Types)
	{
		const FStructType* StructType = It.Value;
		// Don't need to emit declaration for external types
		if (!StructType->IsExternal())
		{
			OutCode.Appendf(TEXT("struct %s\n"), StructType->Name);
			OutCode.Append(TEXT("{\n"));
			for (const FStructField& Field : StructType->Fields)
			{
				OutCode.Appendf(TEXT("\t%s %s;\n"), Field.Type.GetName(), Field.Name);
			}
			OutCode.Append(TEXT("};\n"));

			for (const FStructField& Field : StructType->Fields)
			{
				OutCode.Appendf(TEXT("%s %s_Set%s(%s Self, %s Value) { Self.%s = Value; return Self; }\n"),
					StructType->Name, StructType->Name, Field.Name, StructType->Name, Field.Type.GetName(), Field.Name);
			}
			OutCode.Append(TEXT("\n"));
		}
	}
}

namespace Private
{
void SetFieldType(EValueType* FieldTypes, EValueComponentType* ComponentTypes, int32 FieldIndex, int32 ComponentIndex, const FType& Type)
{
	if (Type.IsStruct())
	{
		for (const FStructField& Field : Type.StructType->Fields)
		{
			SetFieldType(FieldTypes, ComponentTypes, FieldIndex + Field.FlatFieldIndex, ComponentIndex + Field.ComponentIndex, Field.Type);
		}
	}
	else
	{
		FieldTypes[FieldIndex] = Type.ValueType;
		const FValueTypeDescription& TypeDesc = GetValueTypeDescription(Type.ValueType);
		for (int32 i = 0; i < TypeDesc.NumComponents; ++i)
		{
			ComponentTypes[ComponentIndex + i] = TypeDesc.ComponentType;
		}
	}
}
} // namespace Private

const FStructType* FStructTypeRegistry::NewType(const FStructTypeInitializer& Initializer)
{
	TArray<FStructFieldInitializer, TInlineAllocator<16>> DerivativeFields;

	const int32 NumFields = Initializer.Fields.Num();
	FStructField* Fields = new(*Allocator) FStructField[NumFields];
	int32 ComponentIndex = 0;
	int32 FlatFieldIndex = 0;
	uint64 Hash = 0u;
	{
		FXxHash64Builder Hasher;
		Hasher.Update(Initializer.Name.GetData(), Initializer.Name.Len() * sizeof(TCHAR));

		for (int32 FieldIndex = 0; FieldIndex < NumFields; ++FieldIndex)
		{
			const FStructFieldInitializer& FieldInitializer = Initializer.Fields[FieldIndex];
			const FType& FieldType = FieldInitializer.Type;

			Hasher.Update(FieldInitializer.Name.GetData(), FieldInitializer.Name.Len() * sizeof(TCHAR));
			if (FieldType.IsStruct())
			{
				Hasher.Update(&FieldType.StructType->Hash, sizeof(FieldType.StructType->Hash));
			}
			else
			{
				Hasher.Update(&FieldType.ValueType, sizeof(FieldType.ValueType));
			}

			FStructField& Field = Fields[FieldIndex];
			Field.Name = MemStack::AllocateString(*Allocator, FieldInitializer.Name);
			Field.Type = FieldType;
			Field.ComponentIndex = ComponentIndex;
			Field.FlatFieldIndex = FlatFieldIndex;
			ComponentIndex += FieldType.GetNumComponents();
			FlatFieldIndex += FieldType.GetNumFlatFields();

			if (!Initializer.bIsDerivativeType)
			{
				const FType FieldDerivativeType = FieldType.GetDerivativeType();
				if (!FieldDerivativeType.IsVoid())
				{
					DerivativeFields.Emplace(FieldInitializer.Name, FieldDerivativeType);
				}
			}
		}
		Hash = Hasher.Finalize().Hash;
	}

	FStructType const* const* PrevStructType = Types.Find(Hash);
	if (PrevStructType)
	{
		return *PrevStructType;
	}

	EValueComponentType* ComponentTypes = new(*Allocator) EValueComponentType[ComponentIndex];
	EValueType* FlatFieldTypes = new(*Allocator) EValueType[FlatFieldIndex];
	for (int32 FieldIndex = 0; FieldIndex < NumFields; ++FieldIndex)
	{
		const FStructField& Field = Fields[FieldIndex];
		Private::SetFieldType(FlatFieldTypes, ComponentTypes, Field.FlatFieldIndex, Field.ComponentIndex, Field.Type);
	}

	FStructType* StructType = new(*Allocator) FStructType();
	StructType->Name = MemStack::AllocateString(*Allocator, Initializer.Name);
	StructType->Hash = Hash;
	StructType->Fields = MakeArrayView(Fields, NumFields);
	StructType->ComponentTypes = MakeArrayView(ComponentTypes, ComponentIndex);
	StructType->FlatFieldTypes = MakeArrayView(FlatFieldTypes, FlatFieldIndex);

	Types.Add(Hash, StructType);

	if (DerivativeFields.Num() > 0)
	{
		const FString DerivativeTypeName = FString(Initializer.Name) + TEXT("_Deriv");
		FStructTypeInitializer DerivativeTypeInitializer;
		DerivativeTypeInitializer.Name = DerivativeTypeName;
		DerivativeTypeInitializer.Fields = DerivativeFields;
		DerivativeTypeInitializer.bIsDerivativeType = true;
		StructType->DerivativeType = NewType(DerivativeTypeInitializer);
	}

	return StructType;
}

const FStructType* FStructTypeRegistry::NewExternalType(FStringView Name)
{
	uint64 Hash = 0u;
	{
		FXxHash64Builder Hasher;
		Hasher.Update(Name.GetData(), Name.Len() * sizeof(TCHAR));
		Hash = Hasher.Finalize().Hash;
	}

	FStructType* StructType = new(*Allocator) FStructType();
	StructType->Name = MemStack::AllocateString(*Allocator, Name);
	StructType->Hash = Hash;
	Types.Add(Hash, StructType);
	return StructType;
}

const FStructType* FStructTypeRegistry::FindType(uint64 Hash) const
{
	FStructType const* const* PrevType = Types.Find(Hash);
	return PrevType ? *PrevType : nullptr;
}

} // namespace Shader
} // namespace UE
