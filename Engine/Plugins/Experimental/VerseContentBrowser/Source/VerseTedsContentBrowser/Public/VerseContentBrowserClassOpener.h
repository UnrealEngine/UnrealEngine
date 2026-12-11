// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "Features/IModularFeature.h"
#include "UObject/NameTypes.h"

/**
 * Opens the Verse Content Browser's classes and interfaces by Verse path. Registered as a modular feature under
 * GetModularFeatureName(); the first one registered is used. Game thread only.
 */
class IVerseContentBrowserClassOpener : public IModularFeature
{
public:
	static FName GetModularFeatureName()
	{
		static const FName FeatureName(TEXT("VerseContentBrowserClassOpener"));
		return FeatureName;
	}

	/** Shows the class or interface at VersePath, a Verse path such as "/domain.com/Module/my_class". */
	virtual void OpenClass(const FString& VersePath) = 0;
};
