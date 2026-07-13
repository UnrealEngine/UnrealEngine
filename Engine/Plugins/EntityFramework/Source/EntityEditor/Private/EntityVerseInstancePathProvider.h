// Copyright Epic Games, Inc. All Rights Reserved.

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
