// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Bindings/ImplicitConverters/MVVMColorImplicitConverter.h"

#include "Math/Color.h"
#include "Styling/SlateColor.h"
#include "UObject/UnrealType.h"

#include <type_traits>

bool FMVVMColorImplicitConverter::CanConvertImplicitly(const FProperty* Source, const FProperty* Destination)
{
	const FStructProperty* SourceStruct = CastField<const FStructProperty>(Source);
	const FStructProperty* DestinationStruct = CastField<const FStructProperty>(Destination);
	if (SourceStruct == nullptr || DestinationStruct == nullptr)
	{
		return false;
	}

	UScriptStruct* LinearColorType = TBaseStructure<FLinearColor>::Get();
	UScriptStruct* SlateColorType = TBaseStructure<FSlateColor>::Get();

	return (SourceStruct->Struct == LinearColorType && DestinationStruct->Struct == SlateColorType)
		|| (SourceStruct->Struct == SlateColorType && DestinationStruct->Struct == LinearColorType);
}

void FMVVMColorImplicitConverter::ConvertImplicitly(const FProperty* Source, const FProperty* Destination, void* Data)
{
	if (Data == nullptr)
	{
		return;
	}

	const FStructProperty* SourceStruct = CastField<const FStructProperty>(Source);
	const FStructProperty* DestinationStruct = CastField<const FStructProperty>(Destination);
	if (SourceStruct == nullptr || DestinationStruct == nullptr)
	{
		return;
	}

	UScriptStruct* LinearColorType = TBaseStructure<FLinearColor>::Get();
	UScriptStruct* SlateColorType = TBaseStructure<FSlateColor>::Get();

	// Buffer is sized max(SrcSize, DstSize) and holds the source value at entry. We rebuild the
	// destination type in-place; both color types are trivially destructible (locked by the
	// static_asserts) so no explicit destructor call is needed before the placement-new.
	static_assert(std::is_trivially_destructible_v<FLinearColor>, "FLinearColor became non-trivially destructible; this converter needs an explicit ~FLinearColor() call before placement-new.");
	static_assert(std::is_trivially_destructible_v<FSlateColor>, "FSlateColor became non-trivially destructible; this converter needs an explicit ~FSlateColor() call before placement-new.");

	if (SourceStruct->Struct == LinearColorType && DestinationStruct->Struct == SlateColorType)
	{
		const FLinearColor LinearValue = *static_cast<const FLinearColor*>(Data);
		new (Data) FSlateColor(LinearValue);
		return;
	}

	if (SourceStruct->Struct == SlateColorType && DestinationStruct->Struct == LinearColorType)
	{
		// GetSpecifiedColor resolves the Specified and ColorTable modes; the style-driven modes
		// (Foreground, Subdued) need an FWidgetStyle we lack here, so they yield the stored literal.
		const FLinearColor LinearValue = static_cast<const FSlateColor*>(Data)->GetSpecifiedColor();
		new (Data) FLinearColor(LinearValue);
		return;
	}
}
