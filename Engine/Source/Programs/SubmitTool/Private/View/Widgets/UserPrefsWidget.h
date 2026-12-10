// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"

class FNumericProperty;
class FProperty;
class FStructOnScope;
class UEnum;

/**
 * Lists every property of the structs in FSubmitToolUserPrefsRegistry, grouped by category,
 * with an editor picked from the property type and a reset-to-default button.
 */
class SUserPrefsWidget final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SUserPrefsWidget) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Saves every registered prefs struct to disk. */
	virtual ~SUserPrefsWidget() override;

private:
	struct FPrefRow
	{
		const FProperty* Property = nullptr;
		TFunction<void*()> GetContainer;
		TSharedPtr<FStructOnScope> Defaults;
		FText DisplayName;
		FText Description;

		void* GetValuePtr() const;
		const void* GetDefaultValuePtr() const;
		bool IsDefault() const;
		void ResetToDefault() const;
	};

	struct FCategory
	{
		FString Name;
		TArray<TSharedRef<FPrefRow>> Rows;
	};

	/** UPROPERTY(AdvancedDisplay) is used as the opt-out because metadata is not available in Program builds. */
	static bool IsNoDisplay(const FProperty* Property);

	TArray<FCategory> GatherCategories();
	TSharedRef<SWidget> MakeCategoryWidget(const FCategory& Category);
	TSharedRef<SWidget> MakeRowWidget(const TSharedRef<FPrefRow>& Row);
	bool PassesFilter(const FPrefRow& Row) const;
	bool AreAllDefault() const;
	void ResetAll();
	FReply CloseWindow();

	static TSharedRef<SWidget> MakeValueWidget(const TSharedRef<FPrefRow>& Row);
	static TSharedRef<SWidget> MakeEnumWidget(const TSharedRef<FPrefRow>& Row, const UEnum* Enum, const FNumericProperty* UnderlyingProperty);
	static TSharedRef<SWidget> MakeTextWidget(TFunction<FString()> GetValue, TFunction<void(const FString&)> SetValue);
	static FText GetEnumDisplayText(const UEnum* Enum, int32 Index);

	static bool IsUnsignedInteger(const FNumericProperty* Property);

	/** Range an integer property can store, capped to what a double represents exactly. */
	static void GetIntegerRange(const FNumericProperty* Property, double& OutMin, double& OutMax);

	TArray<TSharedRef<FPrefRow>> AllRows;
	FString FilterText;
};
