// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MetasoundFrontendLiteral.h"
#include "MVVMViewModelBase.h"
#include "TechAudioToolsTypes.h"

#include "MetaSoundLiteralViewModel.generated.h"

class UMetaSoundBuilderBase;
class UTechAudioToolsFloatMapping;

/**
 * Viewmodel for converting a float-type MetaSound Literal between Source, Normalized, and Display values.
 *
 * Source values refer to the units or range expected by the MetaSound Literal. Display values refer to a configurable conversion of the Source value.
 * For instance, a "Volume" input might expect a linear gain value in the MetaSound, but users may wish to display the value as decibels.
 *
 * The Normalized value is to be used for UI elements such as sliders and knobs.
 *
 * The Literal variable belonging to this viewmodel is expected to be bound to the Literal variable of a MetaSoundInputViewModel using a two-way
 * binding for bidirectional updates. Doing so will ensure all updates to the input in the MetaSound Editor are reflected in your widget and vice versa.
 *
 * This viewmodel should most likely use the Create Instance setting, along with the Expose Instance in Editor option. This allows designers to easily
 * configure units and range settings in the Details panel of instances of the owning widget.
 *
 * @see UTechAudioToolsFloatMapping for unit conversion and range mapping logic.
 */
UCLASS(BlueprintType, EditInlineNew, DefaultToInstanced, CollapseCategories, DisplayName = "MetaSound Literal Float Viewmodel")
class UMetaSoundLiteralViewModel_Float : public UMVVMViewModelBase
{
	GENERATED_BODY()

protected:
	// If true, the NormalizedValue will be mapped to the DisplayRange, else mapped to the SourceRange.
	UPROPERTY(BlueprintReadWrite, EditAnywhere, FieldNotify, Getter = "IsShowingDisplayValues", Setter = "SetShowDisplayValues", Category = "Float Literal")
	bool bShowDisplayValues = true;

	// The bound MetaSound Literal value. Should be bound using a two-way binding with the Literal variable of a MetaSoundInputViewModel.
	UPROPERTY(BlueprintReadWrite, FieldNotify, Setter, Category = "Float Literal", meta = (AllowPrivateAccess))
	FMetasoundFrontendLiteral Literal;

	// The value of the bound Literal as a float.
	UPROPERTY(BlueprintReadWrite, FieldNotify, Getter, Setter, Category = "Float Literal", meta = (AllowPrivateAccess))
	float SourceValue = 0.f;

	/**
	 * The normalized (0-1) representation of the value currently surfaced to the UI. If bShowDisplayValues is true, this is DisplayValue mapped into
	 * 0-1 space. Otherwise, it's SourceValue mapped into 0-1 space. Used by knobs/sliders purely for visual feedback.
	 */
	UPROPERTY(BlueprintReadWrite, FieldNotify, Getter, Setter, Category = "Float Literal", meta = (AllowPrivateAccess))
	float NormalizedValue = 0.f;

	// The user-facing display value (e.g. dB, Hz, semitones). Can be modified and is automatically converted to the expected SourceRange.
	UPROPERTY(BlueprintReadWrite, FieldNotify, Getter, Setter, Category = "Float Literal", meta = (AllowPrivateAccess))
	float DisplayValue = 0.f;

	// Mapping pair used to convert between float literal, normalized, and display values.
	UPROPERTY(EditAnywhere, Instanced, Category = "Float Range Settings", meta = (AllowPrivateAccess))
	TObjectPtr<UTechAudioToolsFloatMapping> RangeValues;

public:
	// Returns the range minimum of the SourceRange.
	UFUNCTION(BlueprintCallable, BlueprintPure, FieldNotify, Category = "TechAudioTools")
	TECHAUDIOTOOLSMETASOUND_API float GetSourceRangeMin() const;

	// Returns the range maximum of the SourceRange.
	UFUNCTION(BlueprintCallable, BlueprintPure, FieldNotify, Category = "TechAudioTools")
	TECHAUDIOTOOLSMETASOUND_API float GetSourceRangeMax() const;

	// Returns the units associated with the SourceValue.
	UFUNCTION(BlueprintCallable, BlueprintPure, FieldNotify, Category = "TechAudioTools")
	TECHAUDIOTOOLSMETASOUND_API ETechAudioToolsFloatUnit GetSourceUnits() const;

	// Returns the range minimum of the DisplayRange.
	UFUNCTION(BlueprintCallable, BlueprintPure, FieldNotify, Category = "TechAudioTools")
	TECHAUDIOTOOLSMETASOUND_API float GetDisplayRangeMin() const;

	// Returns the range maximum of the DisplayRange.
	UFUNCTION(BlueprintCallable, BlueprintPure, FieldNotify, Category = "TechAudioTools")
	TECHAUDIOTOOLSMETASOUND_API float GetDisplayRangeMax() const;

	// Returns the units associated with the DisplayValue.
	UFUNCTION(BlueprintCallable, BlueprintPure, FieldNotify, Category = "TechAudioTools")
	TECHAUDIOTOOLSMETASOUND_API ETechAudioToolsFloatUnit GetDisplayUnits() const;

	explicit UMetaSoundLiteralViewModel_Float(const FObjectInitializer& ObjectInitializer);

	bool IsShowingDisplayValues() const { return bShowDisplayValues; }
	FMetasoundFrontendLiteral GetLiteral() const { return Literal; }
	float GetSourceValue() const { return SourceValue; }
	float GetNormalizedValue() const { return NormalizedValue; }
	float GetDisplayValue() const { return DisplayValue; }

	TECHAUDIOTOOLSMETASOUND_API void SetShowDisplayValues(bool bInIsShowingDisplayValues);
	TECHAUDIOTOOLSMETASOUND_API void SetLiteral(const FMetasoundFrontendLiteral& InLiteral);
	TECHAUDIOTOOLSMETASOUND_API void SetSourceValue(float InSourceValue);
	TECHAUDIOTOOLSMETASOUND_API void SetNormalizedValue(float InNormalizedValue);
	TECHAUDIOTOOLSMETASOUND_API void SetDisplayValue(float InDisplayValue);

private:
	bool bIsUpdating = false;
};
