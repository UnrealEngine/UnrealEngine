// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Fixture and helpers for the editor tests of the Asset Parameter Override and of the descs that build one.

#include "AnimNextRigVMAsset.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "StructUtils/PropertyBag.h"
#include "UAF/AnimNodes/IUAFAnimNodeDescValidationSink.h"
#include "UObject/Package.h"
#include "Variables/UAFVariableScope.h"

namespace UE::UAF::Tests
{
	// Friend of UUAFRigVMAsset that authors compiled variable data by hand, in place of the editor compiler.
	// The runtime half of these tests is in the UAFAnimNode low-level tests, which have their own fixture in another binary.
	struct FAssetParameterOverrideRefreshTestFixture
	{
		struct FVariable
		{
			FName Name;
			EPropertyBagPropertyType Type;
			EUAFVariableScope Scope;
			const UObject* TypeObject = nullptr;
		};

		template<typename AssetType>
		static AssetType* CreateAsset(TConstArrayView<FVariable> InVariables)
		{
			AssetType* Asset = NewObject<AssetType>(GetTransientPackage(), NAME_None, RF_Transient);

			TArray<FPropertyBagPropertyDesc> Descs;
			for (const FVariable& Variable : InVariables)
			{
				Descs.Emplace(Variable.Name, Variable.Type, Variable.TypeObject);
				Asset->VariableScopes.Add(Variable.Name, Variable.Scope);
			}
			Asset->VariableDefaults.AddProperties(Descs);
			Asset->RebuildVariableNameIndex();

			return Asset;
		}
	};
}

namespace UE::UAF::AnimNode::Tests
{
	namespace AssetParameterOverride
	{
		using FFixture = UE::UAF::Tests::FAssetParameterOverrideRefreshTestFixture;

		// Records what a desc reports from Validate.
		struct FTestValidationSink : public IUAFAnimNodeDescValidationSink
		{
			TArray<FText> Errors;
			TArray<FText> Warnings;

			virtual void AddError(const FText& Message) override
			{
				Errors.Add(Message);
			}

			virtual void AddWarning(const FText& Message) override
			{
				Warnings.Add(Message);
			}
		};
	}
}
