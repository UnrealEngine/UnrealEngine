// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/IFXConverters.h"
#include "Converters/FXConverterFactories.h"
#include "Core/CascadeNiagaraConversionContexts.h"

#include "Particles/Location/ParticleModuleLocationPrimitiveBase.h"

// The primitive location base class can be placed on its own, but has no spawn behavior of its own in Cascade.
class FCascadeLocationPrimitiveBaseConverter : public IFXModuleConverter
{
public:
	virtual UClass* GetInputCascadeModuleClass() const override { return UParticleModuleLocationPrimitiveBase::StaticClass(); }
	virtual const TCHAR* GetConverterName() const override { return TEXT("CascadeLocationPrimitiveBaseConverter"); }

	virtual void Convert(const FFXModuleConverterArgs& Args) override
	{
		// Subclasses reach here through the registry's class walk only when they have no converter of their own.
		if (Args.CascadeModule->GetClass() != UParticleModuleLocationPrimitiveBase::StaticClass())
		{
			Args.EmitterContext->Log(FString::Printf(TEXT("Skipped converting module \"%ls\": no converter for this primitive location."), *Args.CascadeModule->GetClass()->GetName()), ENiagaraMessageSeverity::Warning);
			return;
		}
		Args.EmitterContext->Log(TEXT("Location Primitive Base does nothing in Cascade; nothing to convert."), ENiagaraMessageSeverity::Info, true);
	}
};

TUniquePtr<IFXModuleConverter> CascadeConvFactories::MakeLocationPrimitiveBaseConverter()
{
	return MakeUnique<FCascadeLocationPrimitiveBaseConverter>();
}
