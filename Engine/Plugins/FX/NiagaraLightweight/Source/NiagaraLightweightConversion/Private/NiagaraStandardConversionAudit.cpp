// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "NiagaraStandardConversionAudit.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/Modules/NiagaraStatelessModule_ShapeLocation.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace NiagaraStandardConversion::Audit
{
	enum class ETruth { False, True, Unknown };
	static FString Trim(FString Text) { Text.TrimStartAndEndInline(); return Text; }
	static int32 FindOperator(const FString& Text, const TCHAR* Operator)
	{
		int32 Depth = 0;
		const int32 Length = FCString::Strlen(Operator);
		for (int32 Index = 0; Index + Length <= Text.Len(); ++Index)
		{
			if (Text[Index] == '(') { ++Depth; }
			else if (Text[Index] == ')') { --Depth; }
			if (Depth == 0 && Text.Mid(Index, Length) == Operator) { return Index; }
		}
		return INDEX_NONE;
	}
	static bool HasOuterParentheses(const FString& Text)
	{
		if (!Text.StartsWith(TEXT("(")) || !Text.EndsWith(TEXT(")"))) { return false; }
		int32 Depth = 0;
		for (int32 Index = 0; Index < Text.Len(); ++Index)
		{
			Depth += Text[Index] == '(' ? 1 : Text[Index] == ')' ? -1 : 0;
			if (Depth == 0 && Index != Text.Len() - 1) { return false; }
		}
		return Depth == 0;
	}
	static TOptional<FString> Value(const UNiagaraStatelessModule& Module, const FString& Name)
	{
		if (const FProperty* Property = Module.GetClass()->FindPropertyByName(*Name))
		{
			if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
			{
				return FString(Bool->GetPropertyValue_InContainer(&Module) ? TEXT("true") : TEXT("false"));
			}
			if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property))
			{
				return Enum->GetEnum()->GetNameStringByValue(Enum->GetUnderlyingProperty()->GetSignedIntPropertyValue(Enum->ContainerPtrToValuePtr<void>(&Module)));
			}
			FString Result;
			Property->ExportText_InContainer(0, Result, &Module, nullptr, nullptr, PPF_None);
			return Result;
		}
		return {};
	}
	static ETruth Condition(const UNiagaraStatelessModule& Module, FString Text)
	{
		Text = Trim(Text);
		while (HasOuterParentheses(Text)) { Text = Trim(Text.Mid(1, Text.Len() - 2)); }
		for (const TCHAR* Op : { TEXT("||"), TEXT("&&") })
		{
			const int32 Index = FindOperator(Text, Op);
			if (Index == INDEX_NONE) { continue; }
			const ETruth A = Condition(Module, Text.Left(Index));
			const ETruth B = Condition(Module, Text.Mid(Index + 2));
			if (FCString::Strcmp(Op, TEXT("||")) == 0)
			{
				if (A == ETruth::True || B == ETruth::True) { return ETruth::True; }
				return A == ETruth::False && B == ETruth::False ? ETruth::False : ETruth::Unknown;
			}
			if (A == ETruth::False || B == ETruth::False) { return ETruth::False; }
			return A == ETruth::True && B == ETruth::True ? ETruth::True : ETruth::Unknown;
		}
		for (const TCHAR* Op : { TEXT("=="), TEXT("!=") })
		{
			const int32 Index = FindOperator(Text, Op);
			if (Index == INDEX_NONE) { continue; }
			const TOptional<FString> Left = Value(Module, Trim(Text.Left(Index)));
			if (!Left.IsSet()) { return ETruth::Unknown; }
			FString Right = Trim(Text.Mid(Index + 2));
			int32 Namespace = Right.Find(TEXT("::"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
			if (Namespace != INDEX_NONE) { Right = Right.Mid(Namespace + 2); }
			const bool Equal = Left.GetValue() == Right;
			return (FCString::Strcmp(Op, TEXT("==")) == 0 ? Equal : !Equal) ? ETruth::True : ETruth::False;
		}
		if (Text.StartsWith(TEXT("!")))
		{
			const ETruth Result = Condition(Module, Text.Mid(1));
			return Result == ETruth::True ? ETruth::False : Result == ETruth::False ? ETruth::True : ETruth::Unknown;
		}
		// These native read-only predicates are evaluated without invoking arbitrary UObject code.
		if (Text == TEXT("IsOrientationEnabled()")) { return Condition(Module, TEXT("bApplyOrientation")); }
		if (Text == TEXT("UseScaleCurveRange()") || Text == TEXT("NeedsMeshIndexWeights()"))
		{
			const FStructProperty* Property = FindFProperty<FStructProperty>(Module.GetClass(),
				Text == TEXT("UseScaleCurveRange()") ? TEXT("ScaleDistribution") : TEXT("MeshIndex"));
			if (Property && Text == TEXT("NeedsMeshIndexWeights()") && Property->Struct == FNiagaraDistributionRangeInt::StaticStruct())
			{
				return Property->ContainerPtrToValuePtr<FNiagaraDistributionRangeInt>(&Module)->IsRange() ? ETruth::True : ETruth::False;
			}
			if (Property && Property->Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct()))
			{
				const FNiagaraDistributionBase* Distribution = Property->ContainerPtrToValuePtr<FNiagaraDistributionBase>(&Module);
				const bool Active = Text == TEXT("UseScaleCurveRange()") ? Distribution->IsCurve() : Distribution->IsRange();
				return Active ? ETruth::True : ETruth::False;
			}
			return ETruth::Unknown;
		}
		const TOptional<FString> Result = Value(Module, Text);
		if (Text == TEXT("true") || (Result.IsSet() && Result.GetValue() == TEXT("true"))) { return ETruth::True; }
		if (Text == TEXT("false") || (Result.IsSet() && Result.GetValue() == TEXT("false"))) { return ETruth::False; }
		return ETruth::Unknown;
	}
	static FString PropertyText(const FProperty& Property, const void* Object)
	{
		FString Text;
		Property.ExportText_InContainer(0, Text, Object, nullptr, nullptr, PPF_None);
		return Text;
	}
	static ETruth FieldActivity(const UNiagaraStatelessModule& Module, const FProperty& Property)
	{
		// UI conditions are not a complete runtime contract. Box/plane dimensions receive
		// expansion bias even with surface/edge-only disabled in native SetShaderParameters.
		if (const UNiagaraStatelessModule_ShapeLocation* Shape = Cast<UNiagaraStatelessModule_ShapeLocation>(&Module))
		{
			const bool bBox = Shape->ShapePrimitive == ENSM_ShapePrimitive::Box;
			const bool bPlane = Shape->ShapePrimitive == ENSM_ShapePrimitive::Plane;
			const FName Name = Property.GetFName();
			if ((bBox && Name == TEXT("BoxSurfaceThickness") && Shape->BoxSurfaceExpansion != ENSM_SurfaceExpansionMode::Centered) ||
				(bPlane && Name == TEXT("PlaneEdgeThickness") && Shape->PlaneEdgeExpansion != ENSM_SurfaceExpansionMode::Centered))
			{
				return ETruth::True;
			}
			if ((bBox && Name == TEXT("BoxSurfaceExpansion")) || (bPlane && Name == TEXT("PlaneEdgeExpansion")))
			{
				const FNiagaraDistributionRangeFloat& Thickness = bBox ? Shape->BoxSurfaceThickness : Shape->PlaneEdgeThickness;
				if (!Thickness.IsConstant() || Thickness.Min != 0 || Thickness.Max != 0) { return ETruth::True; }
			}
		}
		const FString EditCondition = Property.GetMetaData(TEXT("EditCondition"));
		return EditCondition.IsEmpty() ? ETruth::True : Condition(Module, EditCondition);
	}
	static FString SemanticValue(const FProperty& Property, const UNiagaraStatelessModule& Module)
	{
		const FStructProperty* Struct = CastField<FStructProperty>(&Property);
		// Integer distributions deliberately do not inherit FNiagaraDistributionBase.
		if (Struct && Struct->Struct == FNiagaraDistributionRangeInt::StaticStruct())
		{
			const FNiagaraDistributionRangeInt* Distribution = Struct->ContainerPtrToValuePtr<FNiagaraDistributionRangeInt>(&Module);
			const FString Mode = FString::FromInt(int32(Distribution->Mode));
			if (Distribution->IsBinding())
			{
				return Mode + TEXT(":") + Distribution->ParameterBinding.GetName().ToString() + TEXT(":") + Distribution->ParameterBinding.GetType().GetName();
			}
			if (Distribution->IsExpression())
			{
				return Mode + TEXT(":") + PropertyText(*Struct->Struct->FindPropertyByName(TEXT("ParameterExpression")), Distribution);
			}
			return Mode + FString::Printf(TEXT(":%d:%d"), Distribution->Min, Distribution->Max);
		}
		if (!Struct || !Struct->Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct()))
		{
			return PropertyText(Property, &Module);
		}
		const void* Data = Struct->ContainerPtrToValuePtr<void>(&Module);
		const FNiagaraDistributionBase* Distribution = static_cast<const FNiagaraDistributionBase*>(Data);
		FString Result = FString::FromInt(int32(Distribution->Mode));
		if (Distribution->IsBinding())
		{
			return Result + TEXT(":") + Distribution->ParameterBinding.GetName().ToString() + TEXT(":") + Distribution->ParameterBinding.GetType().GetName();
		}
		TArray<FName> Fields;
		if (Distribution->IsExpression()) { Fields = { TEXT("ParameterExpression") }; }
		else
		{
			Fields = { TEXT("Min"), TEXT("Max"), TEXT("Values") };
			if (Distribution->IsCurve() || Distribution->IsGradient() || Distribution->IsArray())
			{
				Fields.Append({ TEXT("ValuesTimeRange"), TEXT("LookupValueMode") });
				if (Distribution->IsArray()) { Fields.Append({ TEXT("InterpolationMode"), TEXT("AddressMode") }); }
			}
		}
		for (FName Field : Fields)
		{
			if (const FProperty* Member = Struct->Struct->FindPropertyByName(Field))
			{
				Result += TEXT("|") + Field.ToString() + TEXT("=") + PropertyText(*Member, Data);
			}
		}
		return Result;
	}
}

namespace NiagaraStandardConversion
{
TArray<FFieldAudit> AuditModuleFields(const UNiagaraStatelessModule& Module, const TSet<FName>& Mapped)
{
	using namespace Audit;
	// Non-CDO instances initialize binding type metadata which the CDO intentionally omits.
	TStrongObjectPtr<UNiagaraStatelessModule> Default(NewObject<UNiagaraStatelessModule>(GetTransientPackage(), Module.GetClass(), NAME_None, RF_Transient));
	TArray<FFieldAudit> Result;
	for (TFieldIterator<FProperty> It(Module.GetClass()); It; ++It)
	{
		const FProperty& Property = **It;
		if (!Property.HasAnyPropertyFlags(CPF_Edit) || Property.HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated)) { continue; }
		const FName Name = Property.GetFName();
		const FString Value = SemanticValue(Property, Module);
		// Mapped fields are assessed by their explicit mapping contract, not UI edit conditions:
		// e.g. native initialization can write ribbon width even when its discovery toggle is off.
		if (Mapped.Contains(Name) || Name == TEXT("bModuleEnabled") || Name == TEXT("bDebugDrawEnabled"))
		{
			Result.Add({ Name, EFieldCoverage::Mapped, Value });
			continue;
		}
		const ETruth Active = FieldActivity(Module, Property);
		const EFieldCoverage Coverage = Active == ETruth::False ? EFieldCoverage::Inactive :
			Value == SemanticValue(Property, *Default) ? EFieldCoverage::DefaultEquivalent :
			Active == ETruth::Unknown ? EFieldCoverage::UnknownActivity : EFieldCoverage::Unsupported;
		Result.Add({ Name, Coverage, Value });
	}
	return Result;
}

void ReportModuleAudit(const UNiagaraStatelessModule& Module, const TSet<FName>& Mapped, TArray<FString>& Errors)
{
	for (const FFieldAudit& Field : AuditModuleFields(Module, Mapped))
	{
		if (Field.Coverage == EFieldCoverage::Unsupported || Field.Coverage == EFieldCoverage::UnknownActivity)
		{
			Errors.Add(FString::Printf(TEXT("%s.%s = %s is changed and unmapped%s."),
				*Module.GetClass()->GetName(), *Field.Field.ToString(), *Field.Value,
				Field.Coverage == EFieldCoverage::UnknownActivity ? TEXT(" (activity could not be verified)") : TEXT("")));
		}
	}
}
}
