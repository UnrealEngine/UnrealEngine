// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class UCascadeConvEmitterContext;
class UParticleEmitter;
class UParticleModule;
class UParticleModuleRequired;
class UParticleModuleTypeDataBase;

/** Arguments passed to a module converter (mirrors the Python ModuleConverterArgs). */
struct FFXModuleConverterArgs
{
	UParticleModule* CascadeModule = nullptr;
	UParticleModuleRequired* RequiredModule = nullptr;
	UParticleModuleTypeDataBase* TypeDataModule = nullptr; // may be null
	TArrayView<UParticleModule*> AllModules;
	/** Index of this entry in AllModules; the same module object can appear more than once. */
	int32 ModuleIndex = INDEX_NONE;
	UCascadeConvEmitterContext* EmitterContext = nullptr;

	/** The first enabled module in AllModules of (or derived from) InClass. Disabled modules are never converted, so a sibling must not rely on one. */
	UParticleModule* FindEnabledModule(const UClass* InClass) const;

	/** The first enabled module of (or derived from) InClass after ModuleIndex in AllModules, so run after this one in Cascade. */
	UParticleModule* FindEnabledModuleAfter(const UClass* InClass) const;
};

/** Converts a single Cascade UParticleModule to Niagara module scripts / set-parameter actions. */
class IFXModuleConverter
{
public:
	virtual ~IFXModuleConverter() = default;

	/** The Cascade module class this converter handles (matched by class hierarchy). */
	virtual UClass* GetInputCascadeModuleClass() const = 0;

	/** Short name used for logging. */
	virtual const TCHAR* GetConverterName() const = 0;

	virtual void Convert(const FFXModuleConverterArgs& Args) = 0;
};

/** Converts a Cascade typedata module (or nullptr for the default sprite) to a Niagara renderer. */
class IFXRendererConverter
{
public:
	virtual ~IFXRendererConverter() = default;

	/** The Cascade typedata class this converter handles. nullptr means the default sprite renderer. */
	virtual UClass* GetInputTypeDataClass() const = 0;

	virtual const TCHAR* GetConverterName() const = 0;

	virtual void Convert(UParticleModuleTypeDataBase* TypeDataModule, UParticleModuleRequired* RequiredModule, UCascadeConvEmitterContext* EmitterContext) = 0;
};

/** Converts Cascade emitter + required-module properties to Niagara emitter state. */
class IFXEmitterPropertiesConverter
{
public:
	virtual ~IFXEmitterPropertiesConverter() = default;

	virtual void Convert(UParticleEmitter* CascadeEmitter, UParticleModuleRequired* RequiredModule, UCascadeConvEmitterContext* EmitterContext) = 0;
};
