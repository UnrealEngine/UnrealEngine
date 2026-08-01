// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Bindings/ImplicitConverters/MVVMImplicitConverter.h"

/**
 * Bridges FLinearColor and FSlateColor in MVVM bindings without a conversion function.
 * Once registered, MVVM treats the two as natively interconvertible at compile and runtime,
 * so a binding from a FLinearColor viewmodel property to a FSlateColor destination (e.g. a
 * UTextBlock ColorAndOpacity) is created with one click and resolves silently.
 */
class FMVVMColorImplicitConverter : public FMVVMImplicitConverter
{
public:
	virtual bool CanConvertImplicitly(const FProperty* Source, const FProperty* Destination) override;
	virtual void ConvertImplicitly(const FProperty* Source, const FProperty* Destination, void* Data) override;
};
