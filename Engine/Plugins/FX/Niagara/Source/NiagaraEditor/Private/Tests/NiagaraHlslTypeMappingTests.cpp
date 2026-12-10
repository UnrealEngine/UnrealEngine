// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EdGraphSchema_K2.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Misc/Guid.h"
#include "StructUtils/UserDefinedStruct.h"
#include "INiagaraCompiler.h"
#include "Internationalization/Regex.h"
#include "Kismet2/StructureEditorUtils.h"
#include "NiagaraHlslTranslator.h"
#include "NiagaraCompilationTestUtilities.h"
#include "NiagaraCommon.h"
#include "NiagaraTypes.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/StrongObjectPtr.h"
#include "UserDefinedStructure/UserDefinedStructEditorData.h"

namespace NiagaraHlslTypeMappingTests
{
	/**
	 * The HLSL representation every built-in Niagara type is expected to have. Scalars and vectors map to the HLSL scalar and
	 * vector types of the same component count; positions are float3 once converted to simulation (small world) coordinates;
	 * colours and quaternions are four-component vectors; the matrix is a 4x4 float matrix; enums are stored as int.
	 * Default components: zero, except the quaternion default (identity, w = 1) and the colour default (opaque white).
	 */
	struct FBuiltInTypeCase
	{
		const TCHAR* Label;
		FNiagaraTypeDefinition Type;
		const TCHAR* HlslTypeName;
		TArray<double> DefaultComponents;
	};

	TArray<FBuiltInTypeCase> GetBuiltInTypeCases()
	{
		return {
			{ TEXT("float"), FNiagaraTypeDefinition::GetFloatDef(), TEXT("float"), { 0.0 } },
			{ TEXT("vector 2"), FNiagaraTypeDefinition::GetVec2Def(), TEXT("float2"), { 0.0, 0.0 } },
			{ TEXT("vector"), FNiagaraTypeDefinition::GetVec3Def(), TEXT("float3"), { 0.0, 0.0, 0.0 } },
			{ TEXT("position"), FNiagaraTypeDefinition::GetPositionDef(), TEXT("float3"), { 0.0, 0.0, 0.0 } },
			{ TEXT("vector 4"), FNiagaraTypeDefinition::GetVec4Def(), TEXT("float4"), { 0.0, 0.0, 0.0, 0.0 } },
			{ TEXT("colour"), FNiagaraTypeDefinition::GetColorDef(), TEXT("float4"), { 1.0, 1.0, 1.0, 1.0 } },
			{ TEXT("quaternion"), FNiagaraTypeDefinition::GetQuatDef(), TEXT("float4"), { 0.0, 0.0, 0.0, 1.0 } },
			{ TEXT("matrix"), FNiagaraTypeDefinition::GetMatrix4Def(), TEXT("float4x4"), {} },
			{ TEXT("int"), FNiagaraTypeDefinition::GetIntDef(), TEXT("int"), { 0.0 } },
			{ TEXT("bool"), FNiagaraTypeDefinition::GetBoolDef(), TEXT("bool"), {} },
		};
	}

	/** Splits a literal of the form [constructor](c0, c1, ...) into its constructor name and numeric components. */
	bool ParseVectorLiteral(const FString& Literal, FString& OutConstructor, TArray<double>& OutComponents)
	{
		FRegexMatcher Matcher(FRegexPattern(TEXT("^\\s*([A-Za-z0-9_]*)\\s*\\(([^()]*)\\)\\s*$")), Literal);
		if (!Matcher.FindNext())
		{
			return false;
		}
		OutConstructor = Matcher.GetCaptureGroup(1);
		TArray<FString> Parts;
		Matcher.GetCaptureGroup(2).ParseIntoArray(Parts, TEXT(","), false);
		for (FString& Part : Parts)
		{
			Part.TrimStartAndEndInline();
			FRegexMatcher NumberMatcher(FRegexPattern(TEXT("^[+-]?(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+)(?:[eE][+-]?[0-9]+)?$")), Part);
			if (!NumberMatcher.FindNext())
			{
				return false;
			}
			OutComponents.Add(FCString::Atod(*Part));
		}
		return true;
	}

	/** The member types of an HLSL struct declaration, in declaration order, or an empty array if the text is not one struct. */
	TArray<FString> ParseStructMemberTypes(const FString& Decl, FString& OutStructName, TArray<FString>& OutMemberNames)
	{
		TArray<FString> MemberTypes;
		TArray<FString> MemberNames;
		FRegexMatcher StructMatcher(FRegexPattern(TEXT("^\\s*struct\\s+([A-Za-z0-9_]+)\\s*\\{([^}]*)\\}\\s*;\\s*$")), Decl);
		if (!StructMatcher.FindNext())
		{
			return MemberTypes;
		}
		OutStructName = StructMatcher.GetCaptureGroup(1);
		const FString Body = StructMatcher.GetCaptureGroup(2);
		FRegexMatcher MemberMatcher(FRegexPattern(TEXT("([A-Za-z0-9_]+)\\s+([A-Za-z0-9_]+)\\s*;")), Body);
		int32 PreviousEnd = 0;
		while (MemberMatcher.FindNext())
		{
			if (!Body.Mid(PreviousEnd, MemberMatcher.GetMatchBeginning() - PreviousEnd).TrimStartAndEnd().IsEmpty())
			{
				return {};
			}
			FString MemberName = MemberMatcher.GetCaptureGroup(2);
			if (MemberNames.ContainsByPredicate([MemberName](const FString& Existing) { return Existing.Equals(MemberName, ESearchCase::CaseSensitive); }))
			{
				return {};
			}
			MemberNames.Add(MoveTemp(MemberName));
			MemberTypes.Add(MemberMatcher.GetCaptureGroup(1));
			PreviousEnd = MemberMatcher.GetMatchEnding();
		}
		OutMemberNames = MoveTemp(MemberNames);
		return Body.Mid(PreviousEnd).TrimStartAndEnd().IsEmpty() ? MemberTypes : TArray<FString>();
	}

	/** A transient user struct with a double, an FVector and an int member, the large world coordinate types a user can author. */
	UUserDefinedStruct* CreateLwcUserStruct()
	{
		// Niagara's remap table keys generated structs by name across packages.
		static const FName StructName(*(FString(TEXT("NiagaraHlslTypesLwcStruct_")) + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
		if (UUserDefinedStruct* Existing = FindObject<UUserDefinedStruct>(GetTransientPackage(), *StructName.ToString()))
		{
			return Existing;
		}
		UUserDefinedStruct* Struct = FStructureEditorUtils::CreateUserDefinedStruct(GetTransientPackage(), StructName, RF_Transient);
		if (Struct == nullptr || FStructureEditorUtils::GetVarDesc(Struct).Num() != 1)
		{
			return nullptr;
		}
		const FGuid FirstMember = FStructureEditorUtils::GetVarDesc(Struct)[0].VarGuid;
		FStructureEditorUtils::ChangeVariableType(Struct, FirstMember, FEdGraphPinType(UEdGraphSchema_K2::PC_Real, UEdGraphSchema_K2::PC_Double, nullptr, EPinContainerType::None, false, FEdGraphTerminalType()));
		FStructureEditorUtils::AddVariable(Struct, FEdGraphPinType(UEdGraphSchema_K2::PC_Struct, NAME_None, TBaseStructure<FVector>::Get(), EPinContainerType::None, false, FEdGraphTerminalType()));
		FStructureEditorUtils::AddVariable(Struct, FEdGraphPinType(UEdGraphSchema_K2::PC_Int, NAME_None, nullptr, EPinContainerType::None, false, FEdGraphTerminalType()));
		FStructureEditorUtils::CompileStructure(Struct);
		return Struct;
	}
}

BEGIN_DEFINE_SPEC(FNiagaraHlslTypeMappingSpec, "Niagara.Editor.Compilation.HlslTypes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FNiagaraHlslTypeMappingSpec)

void FNiagaraHlslTypeMappingSpec::Define()
{
	using namespace NiagaraHlslTypeMappingTests;

	// Every built-in type declares its variables with the expected HLSL type; enums and structs use int and their own name.
	It(TEXT("TypeNames"), [this]()
	{
		for (const FBuiltInTypeCase& Case : GetBuiltInTypeCases())
		{
			TestTrue(*FString::Printf(TEXT("The %s type is declared as %s"), Case.Label, Case.HlslTypeName), INiagaraHlslTranslator::GetStructHlslTypeName(Case.Type).Equals(Case.HlslTypeName, ESearchCase::CaseSensitive));
		}
		const FNiagaraTypeDefinition EnumType(StaticEnum<ENiagaraExecutionState>());
		TestTrue(TEXT("An enum type is declared as int"), INiagaraHlslTranslator::GetStructHlslTypeName(EnumType).Equals(TEXT("int"), ESearchCase::CaseSensitive));
		const FNiagaraTypeDefinition StructType(FNiagaraSpawnInfo::StaticStruct());
		TestTrue(TEXT("A struct type is declared with its own struct name"), INiagaraHlslTranslator::GetStructHlslTypeName(StructType).Equals(FNiagaraSpawnInfo::StaticStruct()->GetName(), ESearchCase::CaseSensitive));
	});

	// Default literals construct the type's HLSL type with the documented default components.
	It(TEXT("Defaults"), [this]()
	{
		for (const FBuiltInTypeCase& Case : GetBuiltInTypeCases())
		{
			const FString Literal = INiagaraHlslTranslator::GetHlslDefaultForType(Case.Type);
			if (Case.Type == FNiagaraTypeDefinition::GetMatrix4Def())
			{
				TestTrue(TEXT("The matrix default is zero cast to float4x4"), Literal.Replace(TEXT(" "), TEXT("")).Equals(TEXT("(float4x4)0"), ESearchCase::CaseSensitive));
				continue;
			}
			if (Case.Type == FNiagaraTypeDefinition::GetBoolDef())
			{
				TestTrue(*FString::Printf(TEXT("The bool default is false, got '%s'"), *Literal), Literal.TrimStartAndEnd().Equals(TEXT("(false)"), ESearchCase::CaseSensitive));
				continue;
			}

			FString Constructor;
			TArray<double> Components;
			if (!TestTrue(*FString::Printf(TEXT("The %s default '%s' is a constructor or parenthesised literal"), Case.Label, *Literal), ParseVectorLiteral(Literal, Constructor, Components)))
			{
				continue;
			}
			const bool bConstructorMatches = Components.Num() == 1 ? (Constructor.IsEmpty() || Constructor.Equals(Case.HlslTypeName, ESearchCase::CaseSensitive)) : Constructor.Equals(Case.HlslTypeName, ESearchCase::CaseSensitive);
			TestTrue(*FString::Printf(TEXT("The %s default '%s' constructs %s"), Case.Label, *Literal, Case.HlslTypeName), bConstructorMatches);
			TestEqual(*FString::Printf(TEXT("The %s default '%s' has the documented components"), Case.Label, *Literal), Components, Case.DefaultComponents);
		}

		const FNiagaraTypeDefinition StructType(FNiagaraSpawnInfo::StaticStruct());
		const FString StructLiteral = INiagaraHlslTranslator::GetHlslDefaultForType(StructType);
		const FString ExpectedStructLiteral = FString::Printf(TEXT("(%s)0"), *FNiagaraSpawnInfo::StaticStruct()->GetName());
		TestTrue(TEXT("A struct default is zero cast to the struct type"), StructLiteral.Replace(TEXT(" "), TEXT("")).Equals(ExpectedStructLiteral, ESearchCase::CaseSensitive));
	});

	// Built-in types need no struct declaration; struct types do, and get one.
	It(TEXT("BuiltInTypes"), [this]()
	{
		for (const FBuiltInTypeCase& Case : GetBuiltInTypeCases())
		{
			TestTrue(*FString::Printf(TEXT("The %s type is an HLSL built-in"), Case.Label), INiagaraHlslTranslator::IsBuiltInHlslType(Case.Type));
			FText Error;
			TestTrue(*FString::Printf(TEXT("The %s type gets no struct declaration"), Case.Label), INiagaraHlslTranslator::BuildHLSLStructDecl(Case.Type, Error, false).IsEmpty());
		}
		const FNiagaraTypeDefinition StructType(FNiagaraSpawnInfo::StaticStruct());
		TestFalse(TEXT("A struct type is not an HLSL built-in"), INiagaraHlslTranslator::IsBuiltInHlslType(StructType));
		FText Error;
		TestFalse(TEXT("A struct type gets a struct declaration"), INiagaraHlslTranslator::BuildHLSLStructDecl(StructType, Error, false).IsEmpty());
	});

	// Member access into a vector becomes a lowercase HLSL swizzle; scalars have no members, so the path collapses to the value.
	It(TEXT("VectorPathsAreSwizzles"), [this]()
	{
		// FName compares case-insensitively, but HLSL swizzles are case-sensitive, so the paths are compared as strings.
		auto ConditionedPath = [](const FNiagaraTypeDefinition& Type, FName Member)
		{
			FString Path;
			for (const FName& Part : FNiagaraHlslTranslator::ConditionPropertyPath(Type, { Member }))
			{
				Path += (Path.IsEmpty() ? TEXT("") : TEXT(".")) + Part.ToString();
			}
			return Path;
		};
		TestTrue(TEXT("Vector X is the .x swizzle"), ConditionedPath(FNiagaraTypeDefinition::GetVec3Def(), TEXT("X")).Equals(TEXT("x"), ESearchCase::CaseSensitive));
		TestTrue(TEXT("Position Z is the .z swizzle"), ConditionedPath(FNiagaraTypeDefinition::GetPositionDef(), TEXT("Z")).Equals(TEXT("z"), ESearchCase::CaseSensitive));
		TestTrue(TEXT("Colour A is the .a swizzle"), ConditionedPath(FNiagaraTypeDefinition::GetColorDef(), TEXT("A")).Equals(TEXT("a"), ESearchCase::CaseSensitive));
		TestTrue(TEXT("Quaternion W is the .w swizzle"), ConditionedPath(FNiagaraTypeDefinition::GetQuatDef(), TEXT("W")).Equals(TEXT("w"), ESearchCase::CaseSensitive));
		TestTrue(TEXT("A float's Value member is the float itself"), ConditionedPath(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Value")).IsEmpty());
	});

	// A user struct with large world coordinate members is declared through its simulation (small world) form: double becomes
	// float, FVector becomes float3, int stays int, and CPU and GPU scripts get the same layout so constant buffers agree.
	It(TEXT("LwcUserStructDeclaration"), [this]()
	{
		FNiagaraTestScopedUndoBuffer UndoBuffer;
		TStrongObjectPtr<UUserDefinedStruct> UserStruct(CreateLwcUserStruct());
		if (!TestNotNull(TEXT("The transient user struct is created"), UserStruct.Get()))
		{
			return;
		}
		TestTrue(TEXT("The user struct holds large world coordinate members"), FNiagaraTypeHelper::IsLWCStructure(UserStruct.Get()));

		UScriptStruct* SimulationStruct = FNiagaraTypeHelper::FindNiagaraFriendlyTopLevelStruct(UserStruct.Get(), ENiagaraStructConversion::Simulation);
		if (!TestNotNull(TEXT("The user struct has a simulation form"), SimulationStruct))
		{
			return;
		}
		const FNiagaraTypeDefinition SimulationType(SimulationStruct);
		if (!TestFalse(TEXT("The simulation form has no large world coordinate members"), FNiagaraTypeHelper::IsLWCType(SimulationType)))
		{
			return;
		}
		TestFalse(TEXT("The simulation form is not an HLSL built-in"), INiagaraHlslTranslator::IsBuiltInHlslType(SimulationType));

		FText CpuError;
		FText GpuError;
		const FString CpuDecl = INiagaraHlslTranslator::BuildHLSLStructDecl(SimulationType, CpuError, false);
		const FString GpuDecl = INiagaraHlslTranslator::BuildHLSLStructDecl(SimulationType, GpuError, true);
		TestTrue(*(TEXT("The CPU declaration builds without error: ") + CpuError.ToString()), CpuError.IsEmpty());
		TestTrue(*(TEXT("The GPU declaration builds without error: ") + GpuError.ToString()), GpuError.IsEmpty());

		TArray<FString> ExpectedMemberNames;
		for (TFieldIterator<FProperty> Property(SimulationStruct); Property; ++Property)
		{
			ExpectedMemberNames.Add(Property->GetName());
		}
		for (const TPair<const TCHAR*, const FString*>& Target : { TPair<const TCHAR*, const FString*>(TEXT("CPU"), &CpuDecl), TPair<const TCHAR*, const FString*>(TEXT("GPU"), &GpuDecl) })
		{
			FString StructName;
			TArray<FString> MemberNames;
			const TArray<FString> MemberTypes = ParseStructMemberTypes(*Target.Value, StructName, MemberNames);
			TestTrue(*FString::Printf(TEXT("The %s declaration exposes the reflected member names in order"), Target.Key), MemberNames == ExpectedMemberNames);
			TestTrue(*FString::Printf(TEXT("The %s declaration names the struct as its variables do: %s"), Target.Key, **Target.Value), StructName.Equals(INiagaraHlslTranslator::GetStructHlslTypeName(SimulationType), ESearchCase::CaseSensitive));
			const TCHAR* ExpectedTypes[] = { TEXT("float"), TEXT("float3"), TEXT("int") };
			if (TestEqual(*FString::Printf(TEXT("The %s declaration has three members"), Target.Key), MemberTypes.Num(), int32(UE_ARRAY_COUNT(ExpectedTypes))))
			{
				for (int32 MemberIndex = 0; MemberIndex < MemberTypes.Num(); ++MemberIndex)
				{
					TestTrue(*FString::Printf(TEXT("The %s declaration member %d has type %s: %s"), Target.Key, MemberIndex, ExpectedTypes[MemberIndex], **Target.Value), MemberTypes[MemberIndex].Equals(ExpectedTypes[MemberIndex], ESearchCase::CaseSensitive));
				}
			}
		}
		TestTrue(TEXT("CPU and GPU scripts declare the same layout"), GpuDecl.Equals(CpuDecl, ESearchCase::CaseSensitive));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
