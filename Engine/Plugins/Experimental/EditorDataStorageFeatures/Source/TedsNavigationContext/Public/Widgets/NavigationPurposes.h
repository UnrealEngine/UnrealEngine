// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

namespace UE::Editor::DataStorage::NavigationContext
{

struct FPurposes
{
	static TEDSNAVIGATIONCONTEXT_API const IUiProvider::FPurposeID NavigationBarID;
	static TEDSNAVIGATIONCONTEXT_API const IUiProvider::FPurposeID NavigationContentID;
	static TEDSNAVIGATIONCONTEXT_API const IUiProvider::FPurposeID NavigationViewID;

	static TEDSNAVIGATIONCONTEXT_API IUiProvider::FPurposeInfo NavigationBarPurposeInfo();
	static TEDSNAVIGATIONCONTEXT_API IUiProvider::FPurposeInfo NavigationContentPurposeInfo();
	static TEDSNAVIGATIONCONTEXT_API IUiProvider::FPurposeInfo NavigationViewPurposeInfo();
};

}
