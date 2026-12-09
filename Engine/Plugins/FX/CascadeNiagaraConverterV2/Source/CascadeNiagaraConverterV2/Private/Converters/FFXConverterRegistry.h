// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"
#include "Converters/IFXConverters.h" // complete interface types needed for TUniquePtr members

/**
 * Process-wide registry of Cascade->Niagara converters. Module and renderer converters are looked up by walking the
 * concrete Cascade UClass hierarchy up to the nearest registered base, so subclasses (e.g. the *_Seeded modules)
 * resolve to their base converter automatically.
 */
class FFXConverterRegistry
{
public:
	static FFXConverterRegistry& Get();

	/** Look up the converter for a concrete Cascade module class, walking up the hierarchy. Null if none registered. */
	IFXModuleConverter* FindModuleConverter(UClass* ConcreteClass) const;

	/** Look up the renderer converter for a typedata class (nullptr typedata == default sprite). */
	IFXRendererConverter* FindRendererConverter(UClass* TypeDataClass) const;

	/** The (single) emitter-properties converter. */
	IFXEmitterPropertiesConverter* GetEmitterPropertiesConverter() const;

private:
	FFXConverterRegistry();

	void RegisterModule(TUniquePtr<IFXModuleConverter> Converter);
	void RegisterRenderer(TUniquePtr<IFXRendererConverter> Converter);
	void RegisterEmitterProperties(TUniquePtr<IFXEmitterPropertiesConverter> Converter);

	// Defined in FFXConverterRegistration.cpp - constructs and registers every converter.
	void RegisterAllConverters();

	TMap<UClass*, TUniquePtr<IFXModuleConverter>> ModuleConvertersByClass;
	TMap<UClass*, TUniquePtr<IFXRendererConverter>> RendererConvertersByTypeData; // nullptr key == sprite
	TUniquePtr<IFXEmitterPropertiesConverter> EmitterPropertiesConverter;
};
