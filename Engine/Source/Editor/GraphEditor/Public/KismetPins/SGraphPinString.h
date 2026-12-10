// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Text.h"
#include "SGraphPin.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SWidget.h"

#define UE_API GRAPHEDITOR_API

class SWidget;
class UEdGraphPin;

template <>
struct TWidgetTypeTraits<class SGraphPinString>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

class SGraphPinString : public SGraphPin
{
public:
	SLATE_BEGIN_ARGS(SGraphPinString)
		: _bIsMultiLine(false)
		{}

		/** Whether the default value is edited in a multi-line text box; creators decide per pin type (e.g. the blueprint editor enables this for string pins). */
		SLATE_ARGUMENT(bool, bIsMultiLine)
	SLATE_END_ARGS()

	UE_API void Construct(const FArguments& InArgs, UEdGraphPin* InGraphPinObj);

protected:
	//~ Begin SGraphPin Interface
	UE_API virtual TSharedRef<SWidget>	GetDefaultValueWidget() override;
	//~ End SGraphPin Interface

	UE_API FText GetTypeInValue() const;
	UE_API virtual void SetTypeInValue(const FText& NewTypeInValue, ETextCommit::Type CommitInfo);

	/** @return True if the pin default value field is read-only */
	UE_API bool GetDefaultValueIsReadOnly() const;

private:
	/** True if the default value is edited in a multi-line text box */
	bool bIsMultiLine = false;
};

#undef UE_API
