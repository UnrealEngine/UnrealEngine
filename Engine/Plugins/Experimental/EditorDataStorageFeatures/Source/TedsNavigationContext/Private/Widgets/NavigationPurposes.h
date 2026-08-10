// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

namespace UE::Editor::DataStorage::NavigationContext
{

struct FPurposes
{
	static const IUiProvider::FPurposeID NavigationBarID;
	static const IUiProvider::FPurposeID NavigationContentID;
	static const IUiProvider::FPurposeID NavigationViewID;

	static IUiProvider::FPurposeInfo NavigationBarPurposeInfo();
	static IUiProvider::FPurposeInfo NavigationContentPurposeInfo();
	static IUiProvider::FPurposeInfo NavigationViewPurposeInfo();
};

}
