// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/NameTypes.h"
#include "Containers/Map.h"

namespace UE::Dataflow
{
	struct FAnyTypesRegistry
	{
	public:
		template<typename T>
		static void RegisterTypeStatic(FName TypeName)
		{
			GetInstance().RegisterType<T>(TypeName);
		}
		static bool AreTypesCompatibleStatic(FName TypeA, FName TypeB);
		static FAnyTypesRegistry& GetInstance();

	private:
		typedef bool(*FSupportTypeFunction)(FName);

		FAnyTypesRegistry() {};

		template<typename T>
		void RegisterType(FName TypeName)
		{
			SupportTypeFunctionByName.Add(TypeName, &T::FPolicyType::SupportsTypeStatic);
		}

		bool AreTypesCompatible(FName TypeA, FName TypeB) const;

		TMap<FName,FSupportTypeFunction> SupportTypeFunctionByName;
	};
};

#define UE_DATAFLOW_REGISTER_ANYTYPE(TYPE) UE::Dataflow::FAnyTypesRegistry::RegisterTypeStatic<TYPE>(#TYPE)
