// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraVectorTypeEditorUtilities.h"
#include "StructUtils/StructView.h"

#include "NiagaraEditorSettings.h"
#include "SNiagaraParameterEditor.h"
#include "NiagaraEditorStyle.h"
#include "NiagaraTypes.h"
#include "UObject/Class.h"

#include "Misc/AxisDisplayInfo.h"
#include "Misc/DefaultValueHelper.h"
#include "Settings/EditorStyleSettings.h"
#include "Widgets/Input/SVectorInputBox.h"

template<typename NumericType>
class TNiagaraVectorParameterEditorBase : public SNiagaraParameterEditor
{
	using ThisClass = TNiagaraVectorParameterEditorBase<NumericType>;

public:
	SLATE_BEGIN_ARGS(TNiagaraVectorParameterEditorBase) { }
		SLATE_ARGUMENT(int32, ComponentCount)
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization)
	{
		SNiagaraParameterEditor::Construct(SNiagaraParameterEditor::FArguments()
			.MinimumDesiredWidth(DefaultInputSize * InArgs._ComponentCount)
			.MaximumDesiredWidth(DefaultInputSize * InArgs._ComponentCount));

		bSpatialAxisDisplay = WidgetCustomization.VectorAxisDisplay == ENiagaraVectorAxisDisplay::Spatial;

		ChildSlot
		[
			ConstructVectorWidget(InArgs._ComponentCount, DisplayUnit, WidgetCustomization)
		];
	}

	virtual bool CanChangeContinuously() const override { return true; }
	
protected:
	template<typename TVectorType>
	TVectorType ConvertValue(const TVectorType& InVector) const
	{
		static_assert(std::is_same_v<TVectorType, FVector3f> || std::is_same_v<TVectorType, FVector4f> || std::is_same_v<TVectorType, FVector3d>, "ConvertValue only supports FVector3f, FVector4f and FVector3d");

		const bool bUsingLuf = AxisDisplayInfo::GetAxisDisplayCoordinateSystem() == EAxisList::LeftUpForward;
		if (!bUsingLuf || !bSpatialAxisDisplay)
		{
			return InVector;
		}

		TVectorType ConvertedVector = InVector;
		ConvertedVector.Y = FMath::IsNearlyZero(ConvertedVector.Y) ? 0 : -ConvertedVector.Y;
		return ConvertedVector;
	}

	virtual NumericType GetValue(int32 Index) const = 0;
	virtual void SetValue(int32 Index, NumericType Value) = 0;

private:
	bool bSpatialAxisDisplay = true;

	typedef SNumericVectorInputBox<NumericType, UE::Math::TVector2<NumericType>, 2> SNumericVectorInputBox2;
	typedef SNumericVectorInputBox<NumericType, UE::Math::TVector<NumericType>, 3> SNumericVectorInputBox3;
	typedef SNumericVectorInputBox<NumericType, UE::Math::TVector4<NumericType>, 4> SNumericVectorInputBox4;

	template<typename TArgs, typename TVector>
	TArgs CreateBaseArgs(EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization)
	{
		TOptional<TVector> MinValue;
		TOptional<TVector> MaxValue;
		if (WidgetCustomization.bHasMinValue)
		{
			MinValue = TVector(WidgetCustomization.MinValue);
		}
		if (WidgetCustomization.bHasMaxValue)
		{
			MaxValue = TVector(WidgetCustomization.MaxValue);
		}

		return TArgs()
			.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
			.AllowSpin(true)
			.bColorAxisLabels(true)
			.SpinDelta(NumericType(WidgetCustomization.bHasStepWidth ? WidgetCustomization.StepWidth : 0))
			.OnBeginSliderMovement(this, &ThisClass::BeginSliderMovement)
			.OnEndSliderMovement(this, &ThisClass::EndSliderMovement)
			.TypeInterface(MakeShareable(new TNumericUnitTypeInterface<NumericType>(DisplayUnit)))
			.MinVector(MinValue)
			.MaxVector(MaxValue)
			.MinSliderVector(MinValue)
			.MaxSliderVector(MaxValue)
			.X(this, &ThisClass::GetValueInternal, 0)
			.OnXChanged(this, &ThisClass::ValueChanged, 0)
			.OnXCommitted(this, &ThisClass::ValueCommitted, 0)
			.Y(this, &ThisClass::GetValueInternal, 1)
			.OnYChanged(this, &ThisClass::ValueChanged, 1)
			.OnYCommitted(this, &ThisClass::ValueCommitted, 1);
	}

	template<typename TArguments>
	void SetZArgs(TArguments& Args)
	{
		Args.Z(this, &ThisClass::GetValueInternal, 2)
			.OnZChanged(this, &ThisClass::ValueChanged, 2)
			.OnZCommitted(this, &ThisClass::ValueCommitted, 2);
	}

	template<typename TArguments>
	void SetWArgs(TArguments& Args)
	{
		Args.W(this, &ThisClass::GetValueInternal, 3)
			.OnWChanged(this, &ThisClass::ValueChanged, 3)
			.OnWCommitted(this, &ThisClass::ValueCommitted, 3);
	}

	template<typename TArguments>
	void SetAxisDisplayArgs(TArguments& Args)
	{
		if (bSpatialAxisDisplay)
		{
			Args.Swizzle(AxisDisplayInfo::GetTransformAxisSwizzle())
				.XDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Forward))
				.YDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Left))
				.ZDisplayName(AxisDisplayInfo::GetAxisDisplayName(EAxisList::Up));
		}
		else
		{
			const UEditorStyleSettings* StyleSettings = GetDefault<UEditorStyleSettings>();
			Args.XColor(StyleSettings->XAxisColor)
				.YColor(StyleSettings->YAxisColor)
				.ZColor(StyleSettings->ZAxisColor);
		}
	}

	TSharedRef<SWidget> ConstructVectorWidget(int32 ChannelCount, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization)
	{
		if (ChannelCount == 2)
		{
			typename SNumericVectorInputBox2::FArguments Vector2Args = CreateBaseArgs<typename SNumericVectorInputBox2::FArguments, UE::Math::TVector2<NumericType>>(DisplayUnit, WidgetCustomization);
			Vector2Args
				.XColor(GetDefault<UEditorStyleSettings>()->XAxisColor)
				.YColor(GetDefault<UEditorStyleSettings>()->YAxisColor);
			return SArgumentNew(Vector2Args, SNumericVectorInputBox2);
		}
		if (ChannelCount == 3)
		{
			typename SNumericVectorInputBox3::FArguments Vector3Args = CreateBaseArgs<typename SNumericVectorInputBox3::FArguments, UE::Math::TVector<NumericType>>(DisplayUnit, WidgetCustomization);
			SetZArgs(Vector3Args);
			SetAxisDisplayArgs(Vector3Args);
			return SArgumentNew(Vector3Args, SNumericVectorInputBox3);
		}
		if (ChannelCount == 4)
		{
			typename SNumericVectorInputBox4::FArguments Vector4Args = CreateBaseArgs<typename SNumericVectorInputBox4::FArguments, UE::Math::TVector4<NumericType>>(DisplayUnit, WidgetCustomization);
			SetZArgs(Vector4Args);
			SetWArgs(Vector4Args);
			SetAxisDisplayArgs(Vector4Args);
			return SArgumentNew(Vector4Args, SNumericVectorInputBox4);
		}
		return SNullWidget::NullWidget;
	}

	void BeginSliderMovement()
	{
		ExecuteOnBeginValueChange();
	}

	void EndSliderMovement(NumericType Value)
	{
		ExecuteOnEndValueChange();
	}

	TOptional<NumericType> GetValueInternal(int32 Index) const
	{
		return TOptional<NumericType>(GetValue(Index));
	}

	void ValueChanged(NumericType Value, int32 Index)
	{
		SetValue(Index, Value);
		ExecuteOnValueChanged();
	}

	void ValueCommitted(NumericType Value, ETextCommit::Type CommitInfo, int32 Index)
	{
		if (CommitInfo == ETextCommit::OnEnter || CommitInfo == ETextCommit::OnUserMovedFocus)
		{
			ValueChanged(Value, Index);
		}
	}
};

using SNiagaraVectorParameterEditorBase = TNiagaraVectorParameterEditorBase<float>;

class SNiagaraVector2ParameterEditor : public SNiagaraVectorParameterEditorBase
{
public:
	SLATE_BEGIN_ARGS(SNiagaraVector2ParameterEditor) { }
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization)
	{
		SNiagaraVectorParameterEditorBase::Construct(
			SNiagaraVectorParameterEditorBase::FArguments()
			.ComponentCount(2), DisplayUnit, WidgetCustomization);
	}

	virtual void UpdateInternalValueFromStruct(FConstStructView Struct) override
	{
		checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetVec2Struct(), TEXT("Struct type not supported."));
		FNiagaraTypeDefinition::GetVec2Struct()->CopyScriptStruct(&VectorValue, Struct.GetMemory());
	}

	virtual void UpdateStructFromInternalValue(FStructView Struct) override
	{
		checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetVec2Struct(), TEXT("Struct type not supported."));
		FNiagaraTypeDefinition::GetVec2Struct()->CopyScriptStruct(Struct.GetMemory(), &VectorValue);
	}

protected:
	virtual float GetValue(int32 Index) const override
	{
		return VectorValue[Index];
	}

	virtual void SetValue(int32 Index, float Value) override
	{
		VectorValue[Index] = Value;
	}

private:
	FVector2f VectorValue;
};

TSharedPtr<SNiagaraParameterEditor> FNiagaraEditorVector2TypeUtilities::CreateParameterEditor(const FNiagaraTypeDefinition& ParameterType, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization) const
{
	return SNew(SNiagaraVector2ParameterEditor, DisplayUnit, WidgetCustomization);
}

bool FNiagaraEditorVector2TypeUtilities::CanHandlePinDefaults() const
{
	return true;
}

FString FNiagaraEditorVector2TypeUtilities::GetPinDefaultStringFromValue(const FNiagaraVariable& AllocatedVariable) const
{
	checkf(AllocatedVariable.IsDataAllocated(), TEXT("Can not generate a default value string for an unallocated variable."));

	// NOTE: We can not use ToString() here since the vector pin control doesn't use the standard 'X=0,Y=0' syntax. The string parsing breaks without the parentheses which are not added by default.
	FVector2f Value = AllocatedVariable.GetValue<FVector2f>();
	return FString::Printf(TEXT("(X=%3.3f, Y=%3.3f)"), Value.X, Value.Y);
}

bool FNiagaraEditorVector2TypeUtilities::SetValueFromPinDefaultString(const FString& StringValue, FNiagaraVariable& Variable) const
{
	FVector2f VectorValue = FVector2f::ZeroVector;
	if (VectorValue.InitFromString(StringValue) || !Variable.IsDataAllocated())
	{
		Variable.SetValue<FVector2f>(VectorValue);
		return true;
	}
	return false;
}

FText FNiagaraEditorVector2TypeUtilities::GetSearchTextFromValue(const FNiagaraVariable& AllocatedVariable) const
{
	return FText::FromString(GetPinDefaultStringFromValue(AllocatedVariable));
}

FText FNiagaraEditorVector2TypeUtilities::GetStackDisplayText(const FNiagaraVariable& Variable) const
{
	FVector2f Value = Variable.GetValue<FVector2f>();
	return FText::Format(FText::FromString("({0}, {1})"), Value.X, Value.Y);
}

class SNiagaraVector3ParameterEditor : public SNiagaraVectorParameterEditorBase
{
public:
	SLATE_BEGIN_ARGS(SNiagaraVector3ParameterEditor) { }
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization)
	{
		SNiagaraVectorParameterEditorBase::Construct(
			SNiagaraVectorParameterEditorBase::FArguments()
			.ComponentCount(3), DisplayUnit, WidgetCustomization);
	}

	virtual void UpdateInternalValueFromStruct(FConstStructView Struct) override
	{
		checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetVec3Struct() || Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetPositionStruct(), TEXT("Struct type not supported."));	// LWC_TODO: Support for FVector3d likely required here.
		FNiagaraTypeDefinition::GetVec3Struct()->CopyScriptStruct(&VectorValue, Struct.GetMemory());
	}

	virtual void UpdateStructFromInternalValue(FStructView Struct) override
	{
		checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetVec3Struct() || Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetPositionStruct(), TEXT("Struct type not supported."));
		FNiagaraTypeDefinition::GetVec3Struct()->CopyScriptStruct(Struct.GetMemory(), &VectorValue);
	}

protected:
	virtual float GetValue(int32 Index) const override
	{
		return ConvertValue(VectorValue)[Index];
	}

	virtual void SetValue(int32 Index, float Value) override
	{
		VectorValue = ConvertValue(VectorValue);
		VectorValue[Index] = Value;
		VectorValue = ConvertValue(VectorValue);
	}

private:
	FVector3f VectorValue;
};

TSharedPtr<SNiagaraParameterEditor> FNiagaraEditorVector3TypeUtilities::CreateParameterEditor(const FNiagaraTypeDefinition& ParameterType, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization) const
{
	return SNew(SNiagaraVector3ParameterEditor, DisplayUnit, WidgetCustomization);
}

class SNiagaraDoublePositionParameterEditor : public TNiagaraVectorParameterEditorBase<double>
{
	using Super = TNiagaraVectorParameterEditorBase<double>;

public:
	SLATE_BEGIN_ARGS(SNiagaraDoublePositionParameterEditor) { }
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization)
	{
		Super::Construct(Super::FArguments().ComponentCount(3), DisplayUnit, WidgetCustomization);
	}

	virtual void UpdateInternalValueFromStruct(FConstStructView Struct) override
	{
		if (Struct.GetScriptStruct() == TBaseStructure<FVector>::Get())
		{
			VectorValue = *reinterpret_cast<const FVector*>(Struct.GetMemory());
		}
		else
		{
			checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetPositionStruct(), TEXT("Struct type not supported."));
			VectorValue = FVector(*reinterpret_cast<const FVector3f*>(Struct.GetMemory()));
		}
	}

	virtual void UpdateStructFromInternalValue(FStructView Struct) override
	{
		if (Struct.GetScriptStruct() == TBaseStructure<FVector>::Get())
		{
			*reinterpret_cast<FVector*>(Struct.GetMemory()) = VectorValue;
		}
		else
		{
			checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetPositionStruct(), TEXT("Struct type not supported."));
			*reinterpret_cast<FVector3f*>(Struct.GetMemory()) = FVector3f(VectorValue);
		}
	}

protected:
	virtual double GetValue(int32 Index) const override
	{
		return ConvertValue(VectorValue)[Index];
	}

	virtual void SetValue(int32 Index, double Value) override
	{
		VectorValue = ConvertValue(VectorValue);
		VectorValue[Index] = Value;
		VectorValue = ConvertValue(VectorValue);
	}

private:
	FVector VectorValue = FVector::ZeroVector;
};

TSharedRef<SNiagaraParameterEditor> FNiagaraEditorVector3TypeUtilities::CreateDoublePositionParameterEditor(EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization)
{
	return SNew(SNiagaraDoublePositionParameterEditor, DisplayUnit, WidgetCustomization);
}

bool FNiagaraEditorVector3TypeUtilities::CanHandlePinDefaults() const
{
	return true;
}

FString FNiagaraEditorVector3TypeUtilities::GetPinDefaultStringFromValue(const FNiagaraVariable& AllocatedVariable) const
{
	checkf(AllocatedVariable.IsDataAllocated(), TEXT("Can not generate a default value string for an unallocated variable."));

	// NOTE: We can not use ToString() here since the vector pin control doesn't use the standard 'X=0,Y=0,Z=0' syntax.
	FVector3f Value = AllocatedVariable.GetValue<FVector3f>();
	return FString::Printf(TEXT("%3.3f,%3.3f,%3.3f"), Value.X, Value.Y, Value.Z);
}

bool FNiagaraEditorVector3TypeUtilities::SetValueFromPinDefaultString(const FString& StringValue, FNiagaraVariable& Variable) const
{
	// NOTE: We can not use InitFromString() here since the vector pin control doesn't use the standard 'X=0,Y=0,Z=0' syntax.
	FVector3f Value = FVector3f::ZeroVector;
	if (FDefaultValueHelper::ParseVector(StringValue, Value) || !Variable.IsDataAllocated())
	{
		Variable.SetValue<FVector3f>((FVector3f)Value);
		return true;
	}
	return false;
}

FText FNiagaraEditorVector3TypeUtilities::GetSearchTextFromValue(const FNiagaraVariable& AllocatedVariable) const
{
	return FText::FromString(GetPinDefaultStringFromValue(AllocatedVariable));
}

FText FNiagaraEditorVector3TypeUtilities::GetStackDisplayText(const FNiagaraVariable& Variable) const
{
	FVector3f Value = Variable.GetValue<FVector3f>();
	return FText::Format(FText::FromString("({0}, {1}, {2})"), Value.X, Value.Y, Value.Z);
}

class SNiagaraVector4ParameterEditor : public SNiagaraVectorParameterEditorBase
{
public:
	SLATE_BEGIN_ARGS(SNiagaraVector4ParameterEditor) { }
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization)
	{
		SNiagaraVectorParameterEditorBase::Construct(
			SNiagaraVectorParameterEditorBase::FArguments()
			.ComponentCount(4), DisplayUnit, WidgetCustomization);
	}

	virtual void UpdateInternalValueFromStruct(FConstStructView Struct) override
	{
		checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetVec4Struct(), TEXT("Struct type not supported."));
		FNiagaraTypeDefinition::GetVec4Struct()->CopyScriptStruct(&VectorValue, Struct.GetMemory());
	}

	virtual void UpdateStructFromInternalValue(FStructView Struct) override
	{
		checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetVec4Struct(), TEXT("Struct type not supported."));
		FNiagaraTypeDefinition::GetVec4Struct()->CopyScriptStruct(Struct.GetMemory(), &VectorValue);
	}

protected:
	virtual float GetValue(int32 Index) const override
	{
		return ConvertValue(VectorValue)[Index];
	}

	virtual void SetValue(int32 Index, float Value) override
	{
		VectorValue = ConvertValue(VectorValue);
		VectorValue[Index] = Value;
		VectorValue = ConvertValue(VectorValue);
	}

private:
	FVector4f VectorValue;
};

TSharedPtr<SNiagaraParameterEditor> FNiagaraEditorVector4TypeUtilities::CreateParameterEditor(const FNiagaraTypeDefinition& ParameterType, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization) const
{
	return SNew(SNiagaraVector4ParameterEditor, DisplayUnit, WidgetCustomization);
}

bool FNiagaraEditorVector4TypeUtilities::CanHandlePinDefaults() const
{
	return true;
}

FString FNiagaraEditorVector4TypeUtilities::GetPinDefaultStringFromValue(const FNiagaraVariable& AllocatedVariable) const
{
	checkf(AllocatedVariable.IsDataAllocated(), TEXT("Can not generate a default value string for an unallocated variable."));
	// NOTE: We can not use ToString() here since the vector pin control doesn't use the standard 'X=0,Y=0,Z=0,W=0' syntax.
	FVector4f Value = AllocatedVariable.GetValue<FVector4f>();
	return FString::Printf(TEXT("%3.3f,%3.3f,%3.3f,%3.3f"), Value.X, Value.Y, Value.Z, Value.W);
}

bool FNiagaraEditorVector4TypeUtilities::SetValueFromPinDefaultString(const FString& StringValue, FNiagaraVariable& Variable) const
{
	// NOTE: We can not use InitFromString() here since the vector pin control doesn't use the standard 'X=0,Y=0,Z=0,W=0' syntax.
	FVector4f Value(0, 0, 0, 0);
	if (FDefaultValueHelper::ParseVector4(StringValue, Value) || !Variable.IsDataAllocated())
	{
		Variable.SetValue<FVector4f>(Value);
		return true;
	}
	return false;
}


FText FNiagaraEditorVector4TypeUtilities::GetSearchTextFromValue(const FNiagaraVariable& AllocatedVariable) const
{
	return FText::FromString(GetPinDefaultStringFromValue(AllocatedVariable));
}

FText FNiagaraEditorVector4TypeUtilities::GetStackDisplayText(const FNiagaraVariable& Variable) const
{
	FVector4f Value = Variable.GetValue<FVector4f>();
	return FText::Format(FText::FromString("({0}, {1}, {2}, {3})"), Value.X, Value.Y, Value.Z, Value.W);
}

class SNiagaraQuatParameterEditor : public SNiagaraVectorParameterEditorBase
{
public:
	SLATE_BEGIN_ARGS(SNiagaraQuatParameterEditor) { }
	SLATE_END_ARGS();

	void Construct(const FArguments& InArgs, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization)
	{
		SNiagaraVectorParameterEditorBase::Construct(
			SNiagaraVectorParameterEditorBase::FArguments()
			.ComponentCount(4), DisplayUnit, WidgetCustomization);
	}

	virtual void UpdateInternalValueFromStruct(FConstStructView Struct) override
	{
		checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetQuatStruct(), TEXT("Struct type not supported."));
		FNiagaraTypeDefinition::GetQuatStruct()->CopyScriptStruct(&VectorValue, Struct.GetMemory());
	}

	virtual void UpdateStructFromInternalValue(FStructView Struct) override
	{
		checkf(Struct.GetScriptStruct() == FNiagaraTypeDefinition::GetQuatStruct(), TEXT("Struct type not supported."));
		FNiagaraTypeDefinition::GetQuatStruct()->CopyScriptStruct(Struct.GetMemory(), &VectorValue);
	}

protected:
	virtual float GetValue(int32 Index) const override
	{
		switch (Index)
		{
		case 0:
			return VectorValue.X;
		case 1:
			return VectorValue.Y;
		case 2:
			return VectorValue.Z;
		case 3:
			return VectorValue.W;
		}
		return 0.0f;
	}

	virtual void SetValue(int32 Index, float Value) override
	{
		switch (Index)
		{
		case 0:
			VectorValue.X = Value;
			break;
		case 1:
			VectorValue.Y = Value;
			break;
		case 2:
			VectorValue.Z = Value;
			break;
		case 3:
			VectorValue.W = Value;
			break;
		}
	}

private:
	FQuat4f VectorValue;
};

TSharedPtr<SNiagaraParameterEditor> FNiagaraEditorQuatTypeUtilities::CreateParameterEditor(const FNiagaraTypeDefinition& ParameterType, EUnit DisplayUnit, const FNiagaraInputParameterCustomization& WidgetCustomization) const
{
	return SNew(SNiagaraQuatParameterEditor, DisplayUnit, WidgetCustomization);
}

bool FNiagaraEditorQuatTypeUtilities::CanHandlePinDefaults() const
{
	return true;
}

FString FNiagaraEditorQuatTypeUtilities::GetPinDefaultStringFromValue(const FNiagaraVariable& AllocatedVariable) const
{
	checkf(AllocatedVariable.IsDataAllocated(), TEXT("Can not generate a default value string for an unallocated variable."));
	// NOTE: We can not use ToString() here since the vector pin control doesn't use the standard 'X=0,Y=0,Z=0,W=0' syntax.
	FQuat4f Value = AllocatedVariable.GetValue<FQuat4f>();
	return FString::Printf(TEXT("%3.3f,%3.3f,%3.3f,%3.3f"), Value.X, Value.Y, Value.Z, Value.W);
}

bool FNiagaraEditorQuatTypeUtilities::SetValueFromPinDefaultString(const FString& StringValue, FNiagaraVariable& Variable) const
{
	// NOTE: We can not use InitFromString() here since the vector pin control doesn't use the standard 'X=0,Y=0,Z=0,W=0' syntax.
	FVector4f Value(0, 0, 0, 0);
	if (FDefaultValueHelper::ParseVector4(StringValue, Value) || !Variable.IsDataAllocated())
	{
		FQuat4f Quat(Value.X, Value.Y, Value.Z, Value.W);
		Variable.SetValue<FQuat4f>(Quat);
		return true;
	}
	return false;
}

FText FNiagaraEditorQuatTypeUtilities::GetSearchTextFromValue(const FNiagaraVariable& AllocatedVariable) const
{
	return FText::FromString(GetPinDefaultStringFromValue(AllocatedVariable));
}

FText FNiagaraEditorQuatTypeUtilities::GetStackDisplayText(const FNiagaraVariable& Variable) const
{
	FQuat4f Value = Variable.GetValue<FQuat4f>();
	return FText::Format(FText::FromString("({0}, {1}, {2}, {3})"), Value.X, Value.Y, Value.Z, Value.W);
}

void FNiagaraEditorQuatTypeUtilities::UpdateVariableWithDefaultValue(FNiagaraVariable& Variable) const
{
	checkf(Variable.GetType().GetStruct() == FNiagaraTypeDefinition::GetQuatStruct(), TEXT("Struct type not supported."));
	Variable.SetValue<FQuat4f>(FQuat4f(0, 0, 0, 1));
}

bool FNiagaraEditorNiagaraIDTypeUtilities::CanHandlePinDefaults() const
{
	return true;
}

FString FNiagaraEditorNiagaraIDTypeUtilities::GetPinDefaultStringFromValue(const FNiagaraVariable& AllocatedVariable) const
{
	checkf(AllocatedVariable.IsDataAllocated(), TEXT("Can not generate a default value string for an unallocated variable."));
	FNiagaraID Value = AllocatedVariable.GetValue<FNiagaraID>();
	return FString::Printf(TEXT("%i,%i"), Value.Index, Value.AcquireTag);
}

bool FNiagaraEditorNiagaraIDTypeUtilities::SetValueFromPinDefaultString(const FString& StringValue, FNiagaraVariable& Variable) const
{
	if (StringValue == TEXT("0"))
	{
		// Special case handling of 0 default which is specified in niagara constants and is already present in assets.
		Variable.SetValue(FNiagaraID());
		return true;
	}
	else
	{
		TArray<FString> ValueParts;
		StringValue.ParseIntoArray(ValueParts, TEXT(","));
		if (ValueParts.Num() == 2)
		{
			int32 Index;
			int32 AcquireTag;
			if (LexTryParseString(Index, *ValueParts[0]) && LexTryParseString(AcquireTag, *ValueParts[1]))
			{
				FNiagaraID Value(Index, AcquireTag);
				Variable.SetValue(Value);
				return true;
			}
		}
	}
	return false;
}
