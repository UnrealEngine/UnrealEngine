// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "MetasoundFrontendDocument.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/NameTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

class UStruct;

namespace Metasound::Experimental::Test
{
	/** The values the details panel would offer for InPropertyName, resolved through that property's
	 * GetOptions metadata the same way the details panel resolves it: a "Class.Function" path naming
	 * a static UFUNCTION returning TArray<FPropertyTextFName>. Empty outside editor builds, where the
	 * metadata does not exist. */
	METASOUNDSTANDARDNODES_API TArray<FName> GetChooserOptions(const UStruct& InStruct, FName InPropertyName);

	/** One copy of InSeed per value InPropertyName's chooser offers, with the property set to that value.
	 *
	 * Enumerating the chooser instead of a hand-written list keeps the tested set and the offered set
	 * identical by construction, and makes the automated node tests a test of the chooser itself: an
	 * option offered to the user that the node cannot build is a failure. */
	METASOUNDSTANDARDNODES_API TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateChooserOptionConfigurations(const TInstancedStruct<FMetaSoundFrontendNodeConfiguration>& InSeed, FName InPropertyName);

	template<typename ConfigurationType>
	TArray<TInstancedStruct<FMetaSoundFrontendNodeConfiguration>> CreateChooserOptionConfigurations(FName InPropertyName, const ConfigurationType& InSeed = ConfigurationType())
	{
		return CreateChooserOptionConfigurations(TInstancedStruct<FMetaSoundFrontendNodeConfiguration>::template Make<ConfigurationType>(InSeed), InPropertyName);
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
