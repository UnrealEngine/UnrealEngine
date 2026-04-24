// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"

class SWidget;
class UCineAssembly;

struct FCineAssemblyMetadataWidgets
{
	/** Builds a panel with rows to edit each metadata field in the input assembly, based on its schema's metadata descriptors */
	static TSharedRef<SWidget> MakeEditMenu(UCineAssembly* SubAssembly);
};
