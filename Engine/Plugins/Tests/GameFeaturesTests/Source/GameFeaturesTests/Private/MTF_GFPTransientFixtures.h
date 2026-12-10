// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "Containers/UnrealString.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "Internationalization/Text.h"
#include "Misc/Guid.h"
#include "PluginDescriptor.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Tests/TransientPlugin.h"

/** Builders for transient game feature fixtures: plugins registered from an in-memory descriptor, with no file on disk */
namespace UE::GameFeatures::MTF
{
	inline FPluginDescriptor MakeGameFeatureDescriptor()
	{
		FPluginDescriptor Descriptor;
		Descriptor.bExplicitlyLoaded = true;
		Descriptor.EnabledByDefault = EPluginEnabledByDefault::Disabled;
		Descriptor.bCanContainContent = false;

		return Descriptor;
	}

	// A game feature without an initial state makes the parser log an error, which fails the test.
	inline FString MakeDescriptor(TFunctionRef<void(FPluginDescriptor&)> Mutate)
	{
		FPluginDescriptor Descriptor = MakeGameFeatureDescriptor();
		Mutate(Descriptor);

		return UE::Projects::Testing::FTransientPluginRegistry::MakeDescriptorJson(Descriptor, { { TEXT("BuiltInInitialFeatureState"), MakeShared<FJsonValueString>(TEXT("Installed")) } });
	}

	inline FString MakeLeafDescriptor()
	{
		return MakeDescriptor([](FPluginDescriptor&) {});
	}

	inline FString MakeDescriptorWithDependency(const FString& DependencyName, bool bActivate)
	{
		return MakeDescriptor([&DependencyName, bActivate](FPluginDescriptor& Descriptor)
		{
			FPluginReferenceDescriptor Dependency(DependencyName, true);
			Dependency.bOptional = false;
			Dependency.bActivate = bActivate;
			Descriptor.Plugins.Add(Dependency);
		});
	}

	// Projects has no notion of a game feature, so the folder that makes one is supplied here.
	inline TSharedPtr<IPlugin> RegisterGameFeatureFixture(const FString& FixtureName, const FString& DescriptorJson, FText& OutError, EPluginType Type = EPluginType::Project)
	{
		return UE::Projects::Testing::FTransientPluginRegistry::Register(FixtureName, DescriptorJson, OutError, Type, TEXT("GameFeatures"));
	}

	inline FString NewFixtureName()
	{
		return TEXT("__TransientTest_GFP_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
