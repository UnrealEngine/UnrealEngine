// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseColorStructCustomization.h"

#include "Colors/VerseColor.h"
#include "Misc/OutputDeviceNull.h"

TSharedRef<IPropertyTypeCustomization> FVerseColorStructCustomization::MakeColorInstance()
{
	return MakeShareable(new FVerseColorStructCustomization(false));
}

TSharedRef<IPropertyTypeCustomization> FVerseColorStructCustomization::MakeColorAlphaInstance()
{
	return MakeShareable(new FVerseColorStructCustomization(true));
}

void FVerseColorStructCustomization::GetSortedChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, TArray< TSharedRef<IPropertyHandle> >& OutChildren)
{
	TArray<TSharedPtr<IPropertyHandle>> ColorProperties;
	
	if (bIsColorAlphaCustomization)
	{
		GetColorAlphaProperties(InStructPropertyHandle, ColorProperties);
	}
	else
	{
		GetColorProperties(InStructPropertyHandle, ColorProperties);
	}
	
	for (const TSharedPtr<IPropertyHandle>& Property : ColorProperties)
	{
		OutChildren.Add(Property.ToSharedRef());
	}
}

void FVerseColorStructCustomization::GatherSavedPreColorPickerColors()
{
	SavedPreColorPickerColors.Empty();

	FOutputDeviceNull NullOut;
	TArray<FString> PerObjectValues;
	StructPropertyHandle->GetPerObjectValues(PerObjectValues);

	for (int32 ObjectIndex = 0; ObjectIndex < PerObjectValues.Num(); ++ObjectIndex)
	{
		const FString& ObjValue = PerObjectValues[ObjectIndex];
		
		if (bIsColorAlphaCustomization)
		{
			verse::color_alpha ObjColorAlpha = {};
			StaticStruct<verse::color_alpha>()->ImportText(*ObjValue, &ObjColorAlpha, nullptr, PPF_None, &NullOut, StaticStruct<verse::color_alpha>()->GetName());
			SavedPreColorPickerColors.Add(verse::Colors::ToFLinearColor(ObjColorAlpha));
		}
		else
		{
			verse::color ObjColor = {};
			StaticStruct<verse::color>()->ImportText(*ObjValue, &ObjColor, nullptr, PPF_None, &NullOut, StaticStruct<verse::color>()->GetName());
			SavedPreColorPickerColors.Add(verse::Colors::ToFColor(ObjColor));
		}
	}
}

void FVerseColorStructCustomization::SetLastPickerColorString(const FLinearColor NewColor)
{
	LastPickerColorString.Empty();
	
	//DefaultColor is -MAX_FLT instead of 0.f to prevent the serializer from omitting 0 values when pulling from NewColor.
	if (bIsColorAlphaCustomization)
	{
		verse::color_alpha DefaultColor = {verse::color{-MAX_FLT, -MAX_FLT, -MAX_FLT}, -MAX_FLT};
		verse::color_alpha NewVerseColor = verse::Colors::ToColorAlpha(NewColor);
		StaticStruct<verse::color_alpha>()->ExportText(LastPickerColorString, &NewVerseColor, &DefaultColor, nullptr, PPF_None, nullptr);
	}
	else
	{
		verse::color DefaultColor = {-MAX_FLT, -MAX_FLT, -MAX_FLT};
		FColor NewFColor = NewColor.ToFColor(true);
		verse::color NewVerseColor = verse::Colors::ToColor(NewFColor);
		StaticStruct<verse::color>()->ExportText(LastPickerColorString, &NewVerseColor, &DefaultColor, nullptr, PPF_None, nullptr);
	}
}

TArray<FString> FVerseColorStructCustomization::ConvertToPerObjectColors(const TArray<FLinearOrSrgbColor>& Colors) const
{
	verse::color DefaultColor = {};

	TArray<FString> PerObjectColors;

	for (int32 ColorIndex = 0; ColorIndex < Colors.Num(); ++ColorIndex)
	{
		FString ColorStr;
		
		if (bIsColorAlphaCustomization)
		{
			verse::color_alpha NewVerseColorAlpha = verse::Colors::ToColorAlpha(Colors[ColorIndex].GetSrgb());
			StaticStruct<verse::color_alpha>()->ExportText(ColorStr, &NewVerseColorAlpha, nullptr, nullptr, PPF_None, nullptr);
		}
		else
		{
			verse::color NewVerseColor = verse::Colors::ToColor(Colors[ColorIndex].GetSrgb());
			StaticStruct<verse::color>()->ExportText(ColorStr, &NewVerseColor, nullptr, nullptr, PPF_None, nullptr);
		}
		PerObjectColors.Add(ColorStr);
	}

	return PerObjectColors;
}

FPropertyAccess::Result FVerseColorStructCustomization::GetColorAsLinear(FLinearColor& OutColor) const
{
	// Default to full alpha in case the alpha component is disabled.
	OutColor.A = 1.0f;

	FString StringValue;
	FPropertyAccess::Result Result = StructPropertyHandle->GetValueAsFormattedString(StringValue);

	if(Result == FPropertyAccess::Success)
	{
		FOutputDeviceNull NullOut;
		if (bIsColorAlphaCustomization)
		{
			verse::color_alpha ColorAlpha = {};
			StaticStruct<verse::color_alpha>()->ImportText(*StringValue, &ColorAlpha, nullptr, PPF_None, &NullOut, StaticStruct<verse::color_alpha>()->GetName());
			OutColor = verse::Colors::ToFLinearColor(ColorAlpha);
		}
		else
		{
			verse::color Color = {};
			StaticStruct<verse::color>()->ImportText(*StringValue, &Color, nullptr, PPF_None, &NullOut, StaticStruct<verse::color>()->GetName());
			OutColor = FLinearColor(verse::Colors::ToFColor(Color));	
		}

	}
	else if(Result == FPropertyAccess::MultipleValues)
	{
		OutColor = FLinearColor::White;
	}

	return Result;
}

void FVerseColorStructCustomization::GetColorProperties(TSharedRef<IPropertyHandle> InStructPropertyHandle, TArray<TSharedPtr<IPropertyHandle>>& RGBProperties)
{
	static const FString Red("_R");
	static const FString Green("_G");
	static const FString Blue("_B");
	
	if (RGBProperties.Num() < 3)
	{
		RGBProperties.SetNum(3);
	}

	uint32 NumChildren;
	InStructPropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		TSharedRef<IPropertyHandle> ChildHandle = InStructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef();
		const FName PropertyName = ChildHandle->GetProperty()->GetFName();

		if (PropertyName.ToString().EndsWith(Red))
		{
			RGBProperties[0] = ChildHandle;
		}
		else if (PropertyName.ToString().EndsWith(Green))
		{
			RGBProperties[1] = ChildHandle;
		}
		else if (PropertyName.ToString().EndsWith(Blue))
		{
			RGBProperties[2] = ChildHandle;
		}
	}
}

void FVerseColorStructCustomization::GetColorAlphaProperties(TSharedRef<IPropertyHandle> InStructPropertyHandle, TArray<TSharedPtr<IPropertyHandle>>& RGBAProperties)
{
	static const FString Color("_Color");
	static const FString Alpha("_A");
	
	if (RGBAProperties.Num() < 4)
	{
		RGBAProperties.SetNum(4);
	}
	
	uint32 NumChildren;
	InStructPropertyHandle->GetNumChildren(NumChildren);

	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		TSharedRef<IPropertyHandle> ChildHandle = InStructPropertyHandle->GetChildHandle(ChildIndex).ToSharedRef();
		const FName PropertyName = ChildHandle->GetProperty()->GetFName();

		if (PropertyName.ToString().EndsWith(Color))
		{
			GetColorProperties(ChildHandle, RGBAProperties);
		}
		else if (PropertyName.ToString().EndsWith(Alpha))
		{
			RGBAProperties[3] = ChildHandle;
		}
	}
}
