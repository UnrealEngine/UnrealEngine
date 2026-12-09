// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraStatelessEmitterTemplateFactoryNew.h"
#include "Stateless/NiagaraStatelessEmitterTemplate.h"
#include "NiagaraStatelessEmitterTemplateAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NiagaraStatelessEmitterTemplateFactoryNew)

UNiagaraStatelessEmitterTemplateFactoryNew::UNiagaraStatelessEmitterTemplateFactoryNew(const FObjectInitializer& ObjectInitializer)
{
	SupportedClass = UNiagaraStatelessEmitterTemplateAsset::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UNiagaraStatelessEmitterTemplateFactoryNew::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UNiagaraStatelessEmitterTemplateAsset>(InParent, InClass, InName, Flags);
}

