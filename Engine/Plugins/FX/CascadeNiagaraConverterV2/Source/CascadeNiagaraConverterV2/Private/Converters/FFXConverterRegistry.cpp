// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/FFXConverterRegistry.h"

#include "CascadeNiagaraConverterV2Module.h"
#include "Converters/IFXConverters.h"

#include "Particles/ParticleModule.h"

UParticleModule* FFXModuleConverterArgs::FindEnabledModule(const UClass* InClass) const
{
	if (InClass == nullptr)
	{
		return nullptr;
	}
	for (UParticleModule* Module : AllModules)
	{
		if (Module && Module->bEnabled && Module->IsA(InClass))
		{
			return Module;
		}
	}
	return nullptr;
}

UParticleModule* FFXModuleConverterArgs::FindEnabledModuleAfter(const UClass* InClass) const
{
	if (InClass == nullptr || !AllModules.IsValidIndex(ModuleIndex))
	{
		return nullptr;
	}
	for (int32 Index = ModuleIndex + 1; Index < AllModules.Num(); ++Index)
	{
		UParticleModule* Module = AllModules[Index];
		if (Module != nullptr && Module->bEnabled && Module->IsA(InClass))
		{
			return Module;
		}
	}
	return nullptr;
}

FFXConverterRegistry& FFXConverterRegistry::Get()
{
	static FFXConverterRegistry Instance;
	return Instance;
}

FFXConverterRegistry::FFXConverterRegistry()
{
	RegisterAllConverters();
}

void FFXConverterRegistry::RegisterModule(TUniquePtr<IFXModuleConverter> Converter)
{
	UClass* Key = Converter->GetInputCascadeModuleClass();
	checkf(Key != nullptr, TEXT("Module converter '%s' returned a null input class!"), Converter->GetConverterName());
	checkf(!ModuleConvertersByClass.Contains(Key), TEXT("Duplicate module converter registered for class '%s'!"), *Key->GetName());
	ModuleConvertersByClass.Add(Key, MoveTemp(Converter));
}

void FFXConverterRegistry::RegisterRenderer(TUniquePtr<IFXRendererConverter> Converter)
{
	UClass* Key = Converter->GetInputTypeDataClass(); // may be nullptr (sprite)
	checkf(!RendererConvertersByTypeData.Contains(Key), TEXT("Duplicate renderer converter registered!"));
	RendererConvertersByTypeData.Add(Key, MoveTemp(Converter));
}

void FFXConverterRegistry::RegisterEmitterProperties(TUniquePtr<IFXEmitterPropertiesConverter> Converter)
{
	EmitterPropertiesConverter = MoveTemp(Converter);
}

IFXModuleConverter* FFXConverterRegistry::FindModuleConverter(UClass* ConcreteClass) const
{
	for (UClass* C = ConcreteClass; C != nullptr; C = C->GetSuperClass())
	{
		if (const TUniquePtr<IFXModuleConverter>* Found = ModuleConvertersByClass.Find(C))
		{
			return Found->Get();
		}
	}
	return nullptr;
}

IFXRendererConverter* FFXConverterRegistry::FindRendererConverter(UClass* TypeDataClass) const
{
	// Sprite path: explicit nullptr key.
	if (TypeDataClass == nullptr)
	{
		const TUniquePtr<IFXRendererConverter>* Found = RendererConvertersByTypeData.Find(nullptr);
		return Found ? Found->Get() : nullptr;
	}

	for (UClass* C = TypeDataClass; C != nullptr; C = C->GetSuperClass())
	{
		if (const TUniquePtr<IFXRendererConverter>* Found = RendererConvertersByTypeData.Find(C))
		{
			return Found->Get();
		}
	}
	return nullptr;
}

IFXEmitterPropertiesConverter* FFXConverterRegistry::GetEmitterPropertiesConverter() const
{
	return EmitterPropertiesConverter.Get();
}
