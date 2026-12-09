// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityModifiersModule.h"
#include "EntityEasingModifier.h"
#include "IEntityModifierImplInterface.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectIterator.h"

namespace EntityModifiers
{
	// Key to the type map
	struct FModifierType
	{
		TObjectKey<UClass> ModifierType;
		TObjectKey<UStruct> ValueType;
		TObjectKey<UClass> ImplType;

		friend bool operator==(const FModifierType& A, const FModifierType& B)
		{
			return A.ModifierType == B.ModifierType && A.ValueType == B.ValueType && A.ImplType == B.ImplType;
		}
		
		friend uint32 GetTypeHash(const FModifierType& InPair)
		{
			return HashCombineFast(HashCombineFast(GetTypeHash(InPair.ModifierType), GetTypeHash(InPair.ValueType)), GetTypeHash(InPair.ImplType));
		}
	};

	// Global map of implementer and value-type class path (the t in modifier(t)) -> modifier implementations.
	static TMap<FModifierType, TWeakObjectPtr<const UObject>> GModifierTypeImplMap;

	void RegisterTypes()
	{
		GModifierTypeImplMap.Reset();
		for (TObjectIterator<UClass> It; It; ++It)
		{
			const UClass* Class = *It;
			if (!Class->HasAnyClassFlags(CLASS_Abstract) && Class->ImplementsInterface(UEntityModifierImplInterface::StaticClass()))
			{
				IEntityModifierImplInterface* ImplInterface = Cast<IEntityModifierImplInterface>(Class->GetDefaultObject());
				check(ImplInterface);
				FModifierType Key{ .ModifierType = ImplInterface->GetModifierType(), .ValueType = ImplInterface->GetValueType(), .ImplType = ImplInterface->GetImplType() };
				ensure(!GModifierTypeImplMap.Contains(Key));
				GModifierTypeImplMap.Add(Key, Cast<UObject>(ImplInterface));
			}
		}
	}

	void UnregisterTypes()
	{
		GModifierTypeImplMap.Empty();
	}

	const IEntityModifierImplInterface* GetModifierImpl(TNotNull<UClass*> InModifierType, TNotNull<UStruct*> InStructType, UClass* InImplType)
	{
		const FModifierType Key{ .ModifierType = InModifierType, .ValueType = InStructType, .ImplType = InImplType };
		return Cast<IEntityModifierImplInterface>(GModifierTypeImplMap.FindRef(Key));
	}
}

class FEntityModifiersModule : public IModuleInterface
{
	virtual void StartupModule() override
	{
		FDelayedAutoRegisterHelper(EDelayedRegisterRunPhase::EndOfEngineInit, []()
		{
			EntityModifiers::RegisterTypes();
		});
	}

	virtual void ShutdownModule() override
	{
		EntityModifiers::UnregisterTypes();
	}
};

IMPLEMENT_MODULE(FEntityModifiersModule, EntityModifiers)