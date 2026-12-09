// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Templates/SharedPointer.h"

class IVerseInstanceMessagePathProvider;

namespace UE::EntityEditor
{
	/**
	 * Creates the provider to handle how the message path iterator should traverse Scene Graph entities and components. 
	 */
	TSharedRef<IVerseInstanceMessagePathProvider> MakeVerseInstancePathProvider();
}
