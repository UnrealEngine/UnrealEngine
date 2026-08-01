// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Bindings/ImplicitConverters/MVVMImplicitConverter.h"

/**
 * Bridges TSubclassOf<X> sources to TSoftClassPtr<X> destinations in MVVM bindings without a
 * conversion function. The destination's MetaClass must be a base of the source's MetaClass
 * (TSubclassOf<UUserWidget> -> TSoftClassPtr<UWidget> is allowed, the reverse is not). Without
 * this converter the pair is rejected: the editor marks it Invalid Data Types and the runtime
 * compatibility check refuses it; only the design-time preview had a text-based fallback.
 */
class FMVVMSoftClassImplicitConverter : public FMVVMImplicitConverter
{
public:
	virtual bool CanConvertImplicitly(const FProperty* Source, const FProperty* Destination) override;
	virtual void ConvertImplicitly(const FProperty* Source, const FProperty* Destination, void* Data) override;
};
