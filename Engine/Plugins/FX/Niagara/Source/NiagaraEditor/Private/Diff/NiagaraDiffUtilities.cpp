// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diff/NiagaraDiffUtilities.h"

#include "Curves/CurveFloat.h"
#include "Curves/CurveLinearColor.h"
#include "Curves/CurveVector.h"
#include "Curves/RichCurve.h"
#include "DiffUtils.h"
#include "INiagaraEditorTypeUtilities.h"
#include "NiagaraCommon.h"
#include "NiagaraEditorModule.h"
#include "NiagaraTypes.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "NiagaraDiffUtilities"

namespace NiagaraDiffUtilitiesPrivate
{
	constexpr int32 MaxValueTextLength = 160;

	FText MakeValueText(FString Value)
	{
		if (Value.Len() > MaxValueTextLength)
		{
			Value = Value.Left(MaxValueTextLength) + TEXT("...");
		}
		return FText::FromString(MoveTemp(Value));
	}

	/** Untruncated, so the caller can trim both sides of a change around where they differ. */
	FString PropertyValueToString(const FResolvedProperty& Resolved)
	{
		if (Resolved.Property == nullptr || Resolved.Object == nullptr)
		{
			return LOCTEXT("NoValue", "<none>").ToString();
		}

		if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Resolved.Property))
		{
			return UE::Niagara::Diff::ObjectToText(ObjectProperty->GetObjectPropertyValue_InContainer(Resolved.Object)).ToString();
		}
		if (const FTextProperty* TextProperty = CastField<FTextProperty>(Resolved.Property))
		{
			return TextProperty->GetPropertyValue_InContainer(Resolved.Object).ToString();
		}

		TArray<FString> Elements;
		for (int32 ArrayIndex = 0; ArrayIndex < Resolved.Property->ArrayDim; ++ArrayIndex)
		{
			FString Element;
			Resolved.Property->ExportTextItem_Direct(Element, Resolved.Property->ContainerPtrToValuePtr<void>(Resolved.Object, ArrayIndex), nullptr, nullptr, PPF_None);
			Elements.Add(MoveTemp(Element));
		}
		return Elements.Num() == 1 ? Elements[0] : FString::Printf(TEXT("[%s]"), *FString::Join(Elements, TEXT(", ")));
	}

	/** Uses editor display names, matching the details panel, e.g. "Material Parameters.Parameters[3].Inline Value". */
	FString BuildPropertyLabel(const FPropertySoftPath& Path, const UStruct* Struct, const void* OldData, const void* NewData)
	{
		TArray<FString> Parts;
		for (int32 Depth = 1; ; ++Depth)
		{
			const FPropertySoftPath Truncated = Path.GetRootProperty(Depth);
			const FString Element = Truncated.ToDisplayName(1);
			if (Element.IsNumeric() && !Parts.IsEmpty())
			{
				Parts.Last() += FString::Printf(TEXT("[%s]"), *Element);
			}
			else
			{
				FResolvedProperty Resolved = Truncated.Resolve(Struct, NewData);
				if (Resolved.Property == nullptr)
				{
					Resolved = Truncated.Resolve(Struct, OldData);
				}
				Parts.Add(Resolved.Property ? Resolved.Property->GetDisplayNameText().ToString() : Element);
			}
			if (Truncated == Path)
			{
				break;
			}
		}
		return FString::Join(Parts, TEXT("."));
	}

	/** FProperty::Identical treats NaN as different from itself, which isn't a change for a diff. */
	bool AreBitwiseEqual(const FResolvedProperty& Old, const FResolvedProperty& New)
	{
		if (Old.Property == nullptr || Old.Property != New.Property || Old.Object == nullptr || New.Object == nullptr || !Old.Property->HasAnyPropertyFlags(CPF_IsPlainOldData))
		{
			return false;
		}
		// GetSize covers every element of a fixed-size array, not just the first.
		return FMemory::Memcmp(Old.Property->ContainerPtrToValuePtr<void>(Old.Object), New.Property->ContainerPtrToValuePtr<void>(New.Object), Old.Property->GetSize()) == 0;
	}

	enum class ESummaryMode : uint8
	{
		None,
		/** Curves and distributions are reported as a single change rather than per key. */
		Collapsed,
		/** Attribute bindings cache per-emitter resolution state, so only the authored name and source mode are compared. */
		AttributeBinding,
		/** Compared by name and type; an unnamed variable is unset, and its leftover type doesn't survive saving. */
		Variable,
		/** Variables carrying a value are compared field by field, unless both are unset. */
		UnnamedVariable,
	};

	ESummaryMode GetSummaryMode(const UScriptStruct* Struct)
	{
		if (Struct->IsChildOf(FNiagaraVariableAttributeBinding::StaticStruct()))
		{
			return ESummaryMode::AttributeBinding;
		}
		// Not derived types: FNiagaraVariable also carries a value.
		if (Struct == FNiagaraVariableBase::StaticStruct())
		{
			return ESummaryMode::Variable;
		}
		if (Struct->IsChildOf(FNiagaraVariableBase::StaticStruct()))
		{
			return ESummaryMode::UnnamedVariable;
		}
		const bool bIsCollapsed = Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct())
			|| Struct->IsChildOf(FRichCurve::StaticStruct())
			|| Struct->IsChildOf(FRuntimeFloatCurve::StaticStruct())
			|| Struct->IsChildOf(FRuntimeCurveLinearColor::StaticStruct())
			|| Struct->IsChildOf(FRuntimeVectorCurve::StaticStruct());
		return bIsCollapsed ? ESummaryMode::Collapsed : ESummaryMode::None;
	}

	FPropertySoftPath SummarizePath(const FPropertySoftPath& Path, const UStruct* Struct, const void* Data, ESummaryMode& OutMode)
	{
		OutMode = ESummaryMode::None;
		for (int32 Depth = 1; ; ++Depth)
		{
			const FPropertySoftPath Truncated = Path.GetRootProperty(Depth);
			const FResolvedProperty Resolved = Truncated.Resolve(Struct, Data);
			if (const FStructProperty* StructProperty = CastField<FStructProperty>(Resolved.Property))
			{
				OutMode = GetSummaryMode(StructProperty->Struct);
				if (OutMode != ESummaryMode::None)
				{
					return Truncated;
				}
			}
			if (Truncated == Path)
			{
				return Path;
			}
		}
	}

	/** Compact summaries round numbers and skip tangents; the detailed form is used when the compact ones can't tell two values apart. */
	enum class ESummaryDetail : uint8
	{
		Compact,
		Detailed,
	};

	FString FormatNumber(float Value, ESummaryDetail Detail)
	{
		return Detail == ESummaryDetail::Compact ? FString::Printf(TEXT("%.4g"), Value) : FString::Printf(TEXT("%.9g"), Value);
	}

	FString FormatNumbers(TConstArrayView<float> Values, ESummaryDetail Detail)
	{
		TArray<FString> Parts;
		for (const float Value : Values)
		{
			Parts.Add(FormatNumber(Value, Detail));
		}
		return Parts.Num() == 1 ? Parts[0] : FString::Printf(TEXT("(%s)"), *FString::Join(Parts, TEXT(", ")));
	}

	FString DescribeCurve(const FRichCurve& Curve, ESummaryDetail Detail)
	{
		TArray<FString> Keys;
		for (const FRichCurveKey& Key : Curve.GetConstRefOfKeys())
		{
			if (Detail == ESummaryDetail::Compact)
			{
				Keys.Add(FString::Printf(TEXT("(%s, %s)"), *FormatNumber(Key.Time, Detail), *FormatNumber(Key.Value, Detail)));
			}
			else
			{
				FString Weights;
				if (Key.TangentWeightMode != RCTWM_WeightedNone)
				{
					Weights = FString::Printf(TEXT(", %s %s / %s"), *UEnum::GetValueAsString(Key.TangentWeightMode.GetValue()), *FormatNumber(Key.ArriveTangentWeight, Detail), *FormatNumber(Key.LeaveTangentWeight, Detail));
				}
				Keys.Add(FString::Printf(TEXT("(%s, %s, %s %s, %s / %s%s)"), *FormatNumber(Key.Time, Detail), *FormatNumber(Key.Value, Detail), *UEnum::GetValueAsString(Key.InterpMode.GetValue()), *UEnum::GetValueAsString(Key.TangentMode.GetValue()), *FormatNumber(Key.ArriveTangent, Detail), *FormatNumber(Key.LeaveTangent, Detail), *Weights));
			}
		}
		FString Text = Keys.IsEmpty() ? FString(TEXT("no keys")) : FString::Join(Keys, TEXT(" "));
		if (Detail == ESummaryDetail::Detailed)
		{
			Text += FString::Printf(TEXT(" [default %s, pre %s, post %s]"), *FormatNumber(Curve.DefaultValue, Detail), *UEnum::GetValueAsString(Curve.PreInfinityExtrap.GetValue()), *UEnum::GetValueAsString(Curve.PostInfinityExtrap.GetValue()));
		}
		return Text;
	}

	FString DescribeCurves(TConstArrayView<FRichCurve> Curves, ESummaryDetail Detail)
	{
		if (Curves.Num() == 1)
		{
			return DescribeCurve(Curves[0], Detail);
		}
		TArray<FString> Channels;
		for (const FRichCurve& Curve : Curves)
		{
			Channels.Add(DescribeCurve(Curve, Detail));
		}
		return FString::Join(Channels, TEXT(" | "));
	}

	FString DescribeDistributionValue(const FNiagaraDistributionBase& Distribution, ESummaryDetail Detail)
	{
		const TArray<float>& Constants = Distribution.ChannelConstantsAndRanges;
		switch (Distribution.Mode)
		{
			case ENiagaraDistributionMode::UniformConstant:
			case ENiagaraDistributionMode::NonUniformConstant:
				return FString::Printf(TEXT("Constant %s"), *FormatNumbers(Constants, Detail));
			case ENiagaraDistributionMode::UniformRange:
			case ENiagaraDistributionMode::NonUniformRange:
			{
				const int32 HalfCount = Constants.Num() / 2;
				return FString::Printf(TEXT("Range %s - %s"), *FormatNumbers(MakeArrayView(Constants).Left(HalfCount), Detail), *FormatNumbers(MakeArrayView(Constants).RightChop(HalfCount), Detail));
			}
			case ENiagaraDistributionMode::UniformCurve:
			case ENiagaraDistributionMode::NonUniformCurve:
				return FString::Printf(TEXT("Curve %s"), *DescribeCurves(Distribution.ChannelCurves, Detail));
			case ENiagaraDistributionMode::ColorGradient:
				return FString::Printf(TEXT("Gradient %s"), *DescribeCurves(Distribution.ChannelCurves, Detail));
			case ENiagaraDistributionMode::Binding:
				return FString::Printf(TEXT("Binding %s"), *Distribution.ParameterBinding.GetName().ToString());
			case ENiagaraDistributionMode::Expression:
			{
				if (Detail == ESummaryDetail::Compact)
				{
					return TEXT("Expression");
				}
				static const FProperty* ExpressionProperty = FindFProperty<FProperty>(FNiagaraDistributionBase::StaticStruct(), FName("ParameterExpression"));
				FString ExpressionText;
				ExpressionProperty->ExportTextItem_InContainer(ExpressionText, &Distribution, nullptr, nullptr, PPF_None);
				return FString::Printf(TEXT("Expression %s"), *ExpressionText);
			}
			case ENiagaraDistributionMode::Array:
				return FString::Printf(TEXT("Array %s"), *FormatNumbers(Constants, Detail));
		}
		return FString();
	}

	/** Last resort when even the detailed summaries match: the authored data as exported text, so a real change never reads the same. */
	FString ExportAuthoredText(const FResolvedProperty& Resolved)
	{
		if (Resolved.Property == nullptr || Resolved.Object == nullptr)
		{
			return LOCTEXT("NoValue", "<none>").ToString();
		}
		FString Text;
		const FStructProperty* StructProperty = CastField<FStructProperty>(Resolved.Property);
		if (StructProperty != nullptr && StructProperty->Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct()))
		{
			const void* Distribution = StructProperty->ContainerPtrToValuePtr<void>(Resolved.Object);
			for (TFieldIterator<FProperty> PropertyIt(FNiagaraDistributionBase::StaticStruct()); PropertyIt; ++PropertyIt)
			{
				FString PropertyText;
				PropertyIt->ExportTextItem_InContainer(PropertyText, Distribution, nullptr, nullptr, PPF_None);
				Text += FString::Printf(TEXT("%s%s=%s"), Text.IsEmpty() ? TEXT("") : TEXT(" "), *PropertyIt->GetName(), *PropertyText);
			}
		}
		else
		{
			Resolved.Property->ExportTextItem_InContainer(Text, Resolved.Object, nullptr, nullptr, PPF_None);
		}
		return Text;
	}

	/** Long values are cut down to the part around their first difference, so the truncated pair still reads differently. */
	void MakeValueTextPair(const FString& OldString, const FString& NewString, FText& OutOldText, FText& OutNewText)
	{
		if (OldString.Len() <= MaxValueTextLength && NewString.Len() <= MaxValueTextLength)
		{
			OutOldText = FText::FromString(OldString);
			OutNewText = FText::FromString(NewString);
			return;
		}
		int32 FirstDifference = 0;
		while (FirstDifference < OldString.Len() && FirstDifference < NewString.Len() && OldString[FirstDifference] == NewString[FirstDifference])
		{
			++FirstDifference;
		}
		const int32 WindowStart = FMath::Max(0, FirstDifference - MaxValueTextLength / 4);
		const TCHAR* Prefix = WindowStart > 0 ? TEXT("...") : TEXT("");
		OutOldText = MakeValueText(Prefix + OldString.Mid(WindowStart));
		OutNewText = MakeValueText(Prefix + NewString.Mid(WindowStart));
	}

	FString DescribeDistribution(const FNiagaraDistributionBase& Distribution, ESummaryDetail Detail)
	{
		FString Text = DescribeDistributionValue(Distribution, Detail);
		if (Detail == ESummaryDetail::Detailed)
		{
			Text += FString::Printf(TEXT(" [interpolation %d, address %d, lookup %d, LUT %d]"), int32(Distribution.GetInterpolationMode()), int32(Distribution.GetAddressMode()), int32(Distribution.GetLookupValueMode()), Distribution.MaxLutSampleCount);
		}
		return Text;
	}

	/** Min, Max and the lookup tables on derived distributions are rebuilt from these, so only the base members are authored. */
	/** An unnamed variable is unset, whatever type it carries; that type doesn't survive saving. */
	bool AreVariablesSame(const FNiagaraVariableBase& Old, const FNiagaraVariableBase& New)
	{
		return (Old.GetName().IsNone() && New.GetName().IsNone()) || (Old.GetName() == New.GetName() && Old.GetType() == New.GetType());
	}

	bool AreDistributionsAuthoredEqual(const FNiagaraDistributionBase& Old, const FNiagaraDistributionBase& New)
	{
		for (TFieldIterator<FProperty> PropertyIt(FNiagaraDistributionBase::StaticStruct()); PropertyIt; ++PropertyIt)
		{
			const FStructProperty* StructProperty = CastField<FStructProperty>(*PropertyIt);
			if (StructProperty && StructProperty->Struct == FNiagaraVariableBase::StaticStruct())
			{
				if (!AreVariablesSame(*StructProperty->ContainerPtrToValuePtr<FNiagaraVariableBase>(&Old), *StructProperty->ContainerPtrToValuePtr<FNiagaraVariableBase>(&New)))
				{
					return false;
				}
			}
			else if (!PropertyIt->Identical_InContainer(&Old, &New))
			{
				return false;
			}
		}
		return true;
	}

	const FNiagaraDistributionBase* GetDistribution(const FResolvedProperty& Resolved)
	{
		const FStructProperty* StructProperty = CastField<FStructProperty>(Resolved.Property);
		if (StructProperty == nullptr || Resolved.Object == nullptr || !StructProperty->Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct()))
		{
			return nullptr;
		}
		return StructProperty->ContainerPtrToValuePtr<FNiagaraDistributionBase>(Resolved.Object);
	}

	/** Readable text for curve and distribution values, which are reported as a single change. */
	FString DescribeCollapsedValue(const FResolvedProperty& Resolved, ESummaryDetail Detail)
	{
		const FStructProperty* StructProperty = CastField<FStructProperty>(Resolved.Property);
		if (StructProperty == nullptr || Resolved.Object == nullptr)
		{
			return LOCTEXT("NoValue", "<none>").ToString();
		}

		const void* Value = StructProperty->ContainerPtrToValuePtr<void>(Resolved.Object);
		if (StructProperty->Struct->IsChildOf(FNiagaraDistributionBase::StaticStruct()))
		{
			return DescribeDistribution(*static_cast<const FNiagaraDistributionBase*>(Value), Detail);
		}

		// Runtime curve wrappers hold one or more rich curves as members.
		TArray<FString> Curves;
		if (StructProperty->Struct->IsChildOf(FRichCurve::StaticStruct()))
		{
			Curves.Add(DescribeCurve(*static_cast<const FRichCurve*>(Value), Detail));
		}
		for (TFieldIterator<FStructProperty> MemberIt(StructProperty->Struct); MemberIt; ++MemberIt)
		{
			if (MemberIt->Struct->IsChildOf(FRichCurve::StaticStruct()))
			{
				for (int32 ArrayIndex = 0; ArrayIndex < MemberIt->ArrayDim; ++ArrayIndex)
				{
					Curves.Add(DescribeCurve(*MemberIt->ContainerPtrToValuePtr<FRichCurve>(Value, ArrayIndex), Detail));
				}
			}
		}
		return FString::Join(Curves, TEXT(" | "));
	}

	/** Visible properties plus those tagged NiagaraIncludeInDiff: authored state set through customizations or fixes rather than the details panel. */
	TArray<FPropertySoftPath> GetRootPropertiesToDiff(const UStruct* Struct)
	{
		static const FName IncludeInDiffMetaName("NiagaraIncludeInDiff");

		TArray<FPropertySoftPath> RootPaths = DiffUtils::GetVisiblePropertiesInOrderDeclared(Struct);
		for (TFieldIterator<FProperty> PropertyIt(Struct); PropertyIt; ++PropertyIt)
		{
			if (!PropertyIt->HasAnyPropertyFlags(CPF_Edit) && PropertyIt->HasMetaData(IncludeInDiffMetaName))
			{
				RootPaths.Add(FPropertySoftPath(*PropertyIt));
			}
		}
		return RootPaths;
	}

	FText GetBindingText(const FResolvedProperty& Resolved, const FNameProperty& RootNameProperty)
	{
		if (Resolved.Property == nullptr || Resolved.Object == nullptr)
		{
			return LOCTEXT("NoValue", "<none>");
		}
		const void* Binding = Resolved.Property->ContainerPtrToValuePtr<void>(Resolved.Object);
		return FText::FromName(RootNameProperty.GetPropertyValue_InContainer(Binding));
	}

	bool AreBindingsEquivalent(const FResolvedProperty& Old, const FResolvedProperty& New, FText& OutOldText, FText& OutNewText)
	{
		static const FNameProperty* RootNameProperty = FindFProperty<FNameProperty>(FNiagaraVariableAttributeBinding::StaticStruct(), FName("RootName"));
		static const FProperty* SourceModeProperty = FindFProperty<FProperty>(FNiagaraVariableAttributeBinding::StaticStruct(), FName("BindingSourceMode"));

		OutOldText = GetBindingText(Old, *RootNameProperty);
		OutNewText = GetBindingText(New, *RootNameProperty);
		if (Old.Property == nullptr || New.Property == nullptr || Old.Object == nullptr || New.Object == nullptr)
		{
			return false;
		}
		const void* OldBinding = Old.Property->ContainerPtrToValuePtr<void>(Old.Object);
		const void* NewBinding = New.Property->ContainerPtrToValuePtr<void>(New.Object);
		const bool bSameSourceMode = SourceModeProperty->Identical_InContainer(OldBinding, NewBinding);
		if (!bSameSourceMode && OutOldText.EqualTo(OutNewText))
		{
			FString OldMode;
			FString NewMode;
			SourceModeProperty->ExportTextItem_InContainer(OldMode, OldBinding, nullptr, nullptr, PPF_None);
			SourceModeProperty->ExportTextItem_InContainer(NewMode, NewBinding, nullptr, nullptr, PPF_None);
			OutOldText = FText::FromString(FString::Printf(TEXT("%s (%s)"), *OutOldText.ToString(), *OldMode));
			OutNewText = FText::FromString(FString::Printf(TEXT("%s (%s)"), *OutNewText.ToString(), *NewMode));
		}
		return RootNameProperty->Identical_InContainer(OldBinding, NewBinding) && bSameSourceMode;
	}

	bool AreBothUnnamed(const FResolvedProperty& Old, const FResolvedProperty& New)
	{
		const FNiagaraVariableBase* OldVariable = Old.Property && Old.Object ? Old.Property->ContainerPtrToValuePtr<FNiagaraVariableBase>(Old.Object) : nullptr;
		const FNiagaraVariableBase* NewVariable = New.Property && New.Object ? New.Property->ContainerPtrToValuePtr<FNiagaraVariableBase>(New.Object) : nullptr;
		return OldVariable && NewVariable && OldVariable->GetName().IsNone() && NewVariable->GetName().IsNone();
	}

	FText GetVariableText(const FNiagaraVariableBase& Variable)
	{
		if (Variable.GetName().IsNone())
		{
			return LOCTEXT("NoValue", "<none>");
		}
		return FText::Format(LOCTEXT("VariableFormat", "{0} ({1})"), FText::FromName(Variable.GetName()), Variable.GetType().GetNameText());
	}

	bool AreVariablesEquivalent(const FResolvedProperty& Old, const FResolvedProperty& New, FText& OutOldText, FText& OutNewText)
	{
		const FNiagaraVariableBase* OldVariable = Old.Property && Old.Object ? Old.Property->ContainerPtrToValuePtr<FNiagaraVariableBase>(Old.Object) : nullptr;
		const FNiagaraVariableBase* NewVariable = New.Property && New.Object ? New.Property->ContainerPtrToValuePtr<FNiagaraVariableBase>(New.Object) : nullptr;
		OutOldText = OldVariable ? GetVariableText(*OldVariable) : LOCTEXT("NoValue", "<none>");
		OutNewText = NewVariable ? GetVariableText(*NewVariable) : LOCTEXT("NoValue", "<none>");
		if (OldVariable == nullptr || NewVariable == nullptr)
		{
			return false;
		}
		if (AreVariablesSame(*OldVariable, *NewVariable))
		{
			return true;
		}
		// Distinct types can share a display name, e.g. float and double.
		if (OutOldText.EqualTo(OutNewText))
		{
			OutOldText = FText::FromString(PropertyValueToString(Old));
			OutNewText = FText::FromString(PropertyValueToString(New));
		}
		return false;
	}
}

namespace UE::Niagara::Diff
{
	FMatchResult MatchItems(TConstArrayView<FGuid> OldIds, TConstArrayView<FGuid> NewIds, TConstArrayView<FString> OldFallbackKeys, TConstArrayView<FString> NewFallbackKeys)
	{
		check(OldIds.Num() == OldFallbackKeys.Num() && NewIds.Num() == NewFallbackKeys.Num());

		TArray<int32> NewToOld;
		NewToOld.Init(INDEX_NONE, NewIds.Num());
		TArray<bool> OldUsed;
		OldUsed.Init(false, OldIds.Num());

		TMap<FGuid, int32> OldIndexById;
		for (int32 OldIndex = 0; OldIndex < OldIds.Num(); ++OldIndex)
		{
			if (OldIds[OldIndex].IsValid() && !OldIndexById.Contains(OldIds[OldIndex]))
			{
				OldIndexById.Add(OldIds[OldIndex], OldIndex);
			}
		}
		for (int32 NewIndex = 0; NewIndex < NewIds.Num(); ++NewIndex)
		{
			const int32* OldIndex = NewIds[NewIndex].IsValid() ? OldIndexById.Find(NewIds[NewIndex]) : nullptr;
			if (OldIndex != nullptr && !OldUsed[*OldIndex])
			{
				NewToOld[NewIndex] = *OldIndex;
				OldUsed[*OldIndex] = true;
			}
		}

		TMap<FString, TArray<int32>> UnusedOldIndicesByKey;
		for (int32 OldIndex = 0; OldIndex < OldFallbackKeys.Num(); ++OldIndex)
		{
			if (!OldUsed[OldIndex] && !OldFallbackKeys[OldIndex].IsEmpty())
			{
				UnusedOldIndicesByKey.FindOrAdd(OldFallbackKeys[OldIndex]).Add(OldIndex);
			}
		}
		for (int32 NewIndex = 0; NewIndex < NewFallbackKeys.Num(); ++NewIndex)
		{
			if (NewToOld[NewIndex] != INDEX_NONE || NewFallbackKeys[NewIndex].IsEmpty())
			{
				continue;
			}
			TArray<int32>* Candidates = UnusedOldIndicesByKey.Find(NewFallbackKeys[NewIndex]);
			if (Candidates != nullptr && !Candidates->IsEmpty())
			{
				const int32 OldIndex = (*Candidates)[0];
				Candidates->RemoveAt(0);
				NewToOld[NewIndex] = OldIndex;
				OldUsed[OldIndex] = true;
			}
		}

		FMatchResult Result;
		for (int32 NewIndex = 0; NewIndex < NewToOld.Num(); ++NewIndex)
		{
			if (NewToOld[NewIndex] != INDEX_NONE)
			{
				Result.Matched.Emplace(NewToOld[NewIndex], NewIndex);
			}
			else
			{
				Result.Added.Add(NewIndex);
			}
		}
		for (int32 OldIndex = 0; OldIndex < OldUsed.Num(); ++OldIndex)
		{
			if (!OldUsed[OldIndex])
			{
				Result.Removed.Add(OldIndex);
			}
		}
		return Result;
	}

	void ComputeMoves(FMatchResult& InOutResult)
	{
		// Longest increasing subsequence of old indices, in new order; everything outside it moved.
		const int32 NumMatched = InOutResult.Matched.Num();
		TArray<int32> LengthAt;
		TArray<int32> PreviousAt;
		LengthAt.Init(1, NumMatched);
		PreviousAt.Init(INDEX_NONE, NumMatched);

		int32 BestEnd = INDEX_NONE;
		for (int32 Index = 0; Index < NumMatched; ++Index)
		{
			for (int32 Prior = 0; Prior < Index; ++Prior)
			{
				if (InOutResult.Matched[Prior].Key < InOutResult.Matched[Index].Key && LengthAt[Prior] + 1 > LengthAt[Index])
				{
					LengthAt[Index] = LengthAt[Prior] + 1;
					PreviousAt[Index] = Prior;
				}
			}
			if (BestEnd == INDEX_NONE || LengthAt[Index] > LengthAt[BestEnd])
			{
				BestEnd = Index;
			}
		}

		TSet<int32> Preserved;
		for (int32 Index = BestEnd; Index != INDEX_NONE; Index = PreviousAt[Index])
		{
			Preserved.Add(Index);
		}

		InOutResult.MovedNew.Reset();
		for (int32 Index = 0; Index < NumMatched; ++Index)
		{
			if (!Preserved.Contains(Index))
			{
				InOutResult.MovedNew.Add(InOutResult.Matched[Index].Value);
			}
		}
	}

	void DiffProperties(const UStruct* Struct, const void* OldData, const UObject* OldOuter, const void* NewData, const UObject* NewOuter, const TSet<FName>& IgnoredProperties, FNiagaraDiffEntry& OutParent)
	{
		using namespace NiagaraDiffUtilitiesPrivate;

		const UObject* OldPackage = OldOuter ? OldOuter->GetPackage() : nullptr;
		const UObject* NewPackage = NewOuter ? NewOuter->GetPackage() : nullptr;

		DiffUtils::FDiffParameters DiffParameters;
		DiffParameters.ShouldIgnorePropertyPredicate = [&IgnoredProperties](const FProperty& Property)
		{
			return Property.HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient) || IgnoredProperties.Contains(Property.GetFName());
		};

		for (const FPropertySoftPath& RootPath : GetRootPropertiesToDiff(Struct))
		{
			const FResolvedProperty OldRoot = RootPath.Resolve(Struct, OldData);
			const FResolvedProperty NewRoot = RootPath.Resolve(Struct, NewData);
			if (OldRoot.Property == nullptr || DiffParameters.ShouldIgnorePropertyPredicate(*OldRoot.Property))
			{
				continue;
			}

			DiffParameters.RootPath = RootPath;
			TArray<FPropertySoftPath> DifferingPaths;
			if (DiffUtils::Identical(OldRoot, NewRoot, OldPackage, NewPackage, DiffParameters, DifferingPaths))
			{
				continue;
			}
			if (DifferingPaths.IsEmpty())
			{
				DifferingPaths.Add(RootPath);
			}

			TArray<FPropertySoftPath> ReportedPaths;
			for (const FPropertySoftPath& DifferingPath : DifferingPaths)
			{
				ESummaryMode SummaryMode = ESummaryMode::None;
				FPropertySoftPath ReportedPath = SummarizePath(DifferingPath, Struct, NewData, SummaryMode);
				if (SummaryMode == ESummaryMode::UnnamedVariable)
				{
					if (AreBothUnnamed(ReportedPath.Resolve(Struct, OldData), ReportedPath.Resolve(Struct, NewData)))
					{
						continue;
					}
					ReportedPath = DifferingPath;
					SummaryMode = ESummaryMode::None;
				}
				if (ReportedPaths.Contains(ReportedPath))
				{
					continue;
				}
				ReportedPaths.Add(ReportedPath);

				const FResolvedProperty OldResolved = ReportedPath.Resolve(Struct, OldData);
				const FResolvedProperty NewResolved = ReportedPath.Resolve(Struct, NewData);
				FText OldText;
				FText NewText;
				if (SummaryMode == ESummaryMode::None)
				{
					if (AreBitwiseEqual(OldResolved, NewResolved))
					{
						continue;
					}
					MakeValueTextPair(PropertyValueToString(OldResolved), PropertyValueToString(NewResolved), OldText, NewText);
				}
				else if (SummaryMode == ESummaryMode::Collapsed)
				{
					const FNiagaraDistributionBase* OldDistribution = GetDistribution(OldResolved);
					const FNiagaraDistributionBase* NewDistribution = GetDistribution(NewResolved);
					if (OldDistribution && NewDistribution && AreDistributionsAuthoredEqual(*OldDistribution, *NewDistribution))
					{
						continue;
					}
					FString OldString = DescribeCollapsedValue(OldResolved, ESummaryDetail::Compact);
					FString NewString = DescribeCollapsedValue(NewResolved, ESummaryDetail::Compact);
					if (OldString == NewString)
					{
						OldString = DescribeCollapsedValue(OldResolved, ESummaryDetail::Detailed);
						NewString = DescribeCollapsedValue(NewResolved, ESummaryDetail::Detailed);
					}
					if (OldString == NewString)
					{
						OldString = ExportAuthoredText(OldResolved);
						NewString = ExportAuthoredText(NewResolved);
					}
					MakeValueTextPair(OldString, NewString, OldText, NewText);
				}
				else if (SummaryMode == ESummaryMode::Variable)
				{
					if (AreVariablesEquivalent(OldResolved, NewResolved, OldText, NewText))
					{
						continue;
					}
				}
				else if (AreBindingsEquivalent(OldResolved, NewResolved, OldText, NewText))
				{
					continue;
				}

				FNiagaraDiffEntry& Entry = OutParent.AddChild(ENiagaraDiffKind::Changed, ENiagaraDiffCategory::Property, FText::FromString(BuildPropertyLabel(ReportedPath, Struct, OldData, NewData)));
				Entry.Locator.PropertyPath = ReportedPath;
				Entry.OldValue = OldText;
				Entry.NewValue = NewText;
			}
		}
	}

	void DiffObjects(const UObject* OldObject, const UObject* NewObject, const TSet<FName>& IgnoredProperties, FNiagaraDiffEntry& OutParent)
	{
		if (OldObject == nullptr || NewObject == nullptr)
		{
			if (OldObject != NewObject)
			{
				OutParent.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("ObjectLabel", "Object"), ObjectToText(OldObject), ObjectToText(NewObject));
			}
			return;
		}

		if (OldObject->GetClass() != NewObject->GetClass())
		{
			OutParent.AddChange(ENiagaraDiffCategory::Property, LOCTEXT("ClassLabel", "Class"), OldObject->GetClass()->GetDisplayNameText(), NewObject->GetClass()->GetDisplayNameText());
			return;
		}

		DiffProperties(OldObject->GetClass(), OldObject, OldObject, NewObject, NewObject, IgnoredProperties, OutParent);
	}

	FString ReplacePackageName(const FString& Text, const FString& PackageName)
	{
		FString Result;
		int32 SearchFrom = 0;
		for (int32 Found = Text.Find(PackageName, ESearchCase::CaseSensitive); Found != INDEX_NONE; Found = Text.Find(PackageName, ESearchCase::CaseSensitive, ESearchDir::FromStart, Found + PackageName.Len()))
		{
			const int32 End = Found + PackageName.Len();
			const bool bWholeName = End == Text.Len() || !(FChar::IsAlnum(Text[End]) || Text[End] == TEXT('_'));
			if (bWholeName)
			{
				Result += Text.Mid(SearchFrom, Found - SearchFrom);
				Result += TEXT("<Package>");
				SearchFrom = End;
			}
		}
		Result += Text.Mid(SearchFrom);
		return Result;
	}

	FString GetAssetVersionText(const FNiagaraAssetVersion& Version)
	{
		return FString::Printf(TEXT("%d.%d"), Version.MajorVersion, Version.MinorVersion);
	}

	TOptional<FNiagaraAssetVersion> FindAssetVersion(const FNiagaraVersionedObject& Asset, FStringView VersionText)
	{
		for (const FNiagaraAssetVersion& Version : Asset.GetAllAvailableVersions())
		{
			if (GetAssetVersionText(Version) == VersionText)
			{
				return Version;
			}
		}
		return TOptional<FNiagaraAssetVersion>();
	}

	FMatchResult MatchAssetVersions(TConstArrayView<FNiagaraAssetVersion> OldVersions, TConstArrayView<FNiagaraAssetVersion> NewVersions)
	{
		TArray<FGuid> OldIds;
		TArray<FString> OldKeys;
		for (const FNiagaraAssetVersion& Version : OldVersions)
		{
			OldIds.Add(Version.VersionGuid);
			OldKeys.Add(GetAssetVersionText(Version));
		}
		TArray<FGuid> NewIds;
		TArray<FString> NewKeys;
		for (const FNiagaraAssetVersion& Version : NewVersions)
		{
			NewIds.Add(Version.VersionGuid);
			NewKeys.Add(GetAssetVersionText(Version));
		}
		return MatchItems(OldIds, NewIds, OldKeys, NewKeys);
	}

	void MakeChangedValueTexts(const FString& OldValue, const FString& NewValue, FText& OutOldText, FText& OutNewText)
	{
		NiagaraDiffUtilitiesPrivate::MakeValueTextPair(OldValue, NewValue, OutOldText, OutNewText);
	}

	FText VariableValueToText(const FNiagaraVariable& Variable)
	{
		using namespace NiagaraDiffUtilitiesPrivate;

		if (!Variable.IsDataAllocated())
		{
			return LOCTEXT("NoValue", "<none>");
		}

		TSharedPtr<INiagaraEditorTypeUtilities, ESPMode::ThreadSafe> TypeUtilities = FNiagaraEditorModule::Get().GetTypeUtilities(Variable.GetType());
		if (TypeUtilities.IsValid())
		{
			FText DisplayText = TypeUtilities->GetStackDisplayText(Variable);
			if (!DisplayText.IsEmpty())
			{
				return DisplayText;
			}
		}

		if (const UScriptStruct* ScriptStruct = Variable.GetType().GetScriptStruct())
		{
			FString Value;
			ScriptStruct->ExportText(Value, Variable.GetData(), nullptr, nullptr, PPF_None, nullptr);
			return MakeValueText(MoveTemp(Value));
		}
		return LOCTEXT("UnknownValue", "<unknown>");
	}

	FText ObjectToText(const UObject* Object)
	{
		if (Object == nullptr)
		{
			return LOCTEXT("NoObject", "None");
		}
		return Object->IsAsset() ? FText::FromString(Object->GetPathName()) : Object->GetClass()->GetDisplayNameText();
	}

	FText BoolToText(bool bValue)
	{
		return bValue ? LOCTEXT("True", "true") : LOCTEXT("False", "false");
	}
}

#undef LOCTEXT_NAMESPACE
