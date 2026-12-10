// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Culture.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "MaterialEdit/Widgets/SCharacterUVColorPicker.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Attribute.h"
#include "Misc/Optional.h"
#include "Widgets/Input/NumericTypeInterface.h"

namespace UE::CharacterEditToolsEditor::Private
{
	/**
	 * Shows a slice index as the caller's value for it (e.g. a tint) and maps a typed value back to the nearest slice,
	 * so the slice slider of SCharacterUVColorPicker moves in whole slices while it reads in the caller's units. Without a bound
	 * InGetSliceValue it shows and parses the index.
	 */
	class FUVColorSliceValueTypeInterface : public TDefaultNumericTypeInterface<int32>
	{
	public:
		FUVColorSliceValueTypeInterface(TAttribute<int32> InNumSlices, FOnGetUVColorSliceValue InGetSliceValue)
			: NumSlices(MoveTemp(InNumSlices))
			, GetSliceValue(MoveTemp(InGetSliceValue))
		{
		}

		/** The caller's value in the current culture's decimal format, as the default numeric entries show values. */
		virtual FString ToString(const int32& InSlice) const override
		{
			if (!GetSliceValue.IsBound())
			{
				return TDefaultNumericTypeInterface<int32>::ToString(InSlice);
			}
			const FNumberFormattingOptions Options = FNumberFormattingOptions().SetUseGrouping(false).SetMinimumFractionalDigits(0).SetMaximumFractionalDigits(6);
			return FText::AsNumber(GetSliceValue.Execute(InSlice), &Options).ToString();
		}

		/** A value typed in the current culture's decimal format, or with a '.' as written in code and logs. */
		virtual TOptional<int32> FromString(const FString& InString, const int32& InExistingValue) override
		{
			const FString Trimmed = InString.TrimStartAndEnd();
			double TypedValue = 0.0;
			int32 ParsedLength = 0;
			const bool bParsed = !Trimmed.IsEmpty() && ((FastDecimalFormat::StringToNumber(*Trimmed, Trimmed.Len(),
				FInternationalization::Get().GetCurrentCulture()->GetDecimalNumberFormattingRules(), FNumberParsingOptions::DefaultNoGrouping(), TypedValue, &ParsedLength)
				&& ParsedLength == Trimmed.Len()) || LexTryParseString(TypedValue, *Trimmed));
			if (!GetSliceValue.IsBound() || !bParsed)
			{
				return TDefaultNumericTypeInterface<int32>::FromString(InString, InExistingValue);
			}

			int32 NearestSlice = INDEX_NONE;
			double NearestDistance = TNumericLimits<double>::Max();
			for (int32 Index = 0; Index < NumSlices.Get(); ++Index)
			{
				const double Distance = FMath::Abs(GetSliceValue.Execute(Index) - TypedValue);
				if (Distance < NearestDistance)
				{
					NearestDistance = Distance;
					NearestSlice = Index;
				}
			}
			return NearestSlice == INDEX_NONE ? TOptional<int32>() : TOptional<int32>(NearestSlice);
		}

	private:
		TAttribute<int32> NumSlices;
		FOnGetUVColorSliceValue GetSliceValue;
	};
}
