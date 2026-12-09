// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/NavigationPurposes.h"

#define LOCTEXT_NAMESPACE "TedsNavigationContext"

namespace UE::Editor::DataStorage::NavigationContext
{

const IUiProvider::FPurposeID FPurposes::NavigationBarID(FPurposes::NavigationBarPurposeInfo().GeneratePurposeID());
const IUiProvider::FPurposeID FPurposes::NavigationContentID(FPurposes::NavigationContentPurposeInfo().GeneratePurposeID());
const IUiProvider::FPurposeID FPurposes::NavigationViewID(FPurposes::NavigationViewPurposeInfo().GeneratePurposeID());

IUiProvider::FPurposeInfo FPurposes::NavigationBarPurposeInfo()
{
	return IUiProvider::FPurposeInfo(
		"Navigation", "Bar", NAME_None,
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("NavigationBar_PurposeDescription", "Provides context & history navigation in a horizontal strip.")
	);
}

IUiProvider::FPurposeInfo FPurposes::NavigationContentPurposeInfo()
{
	return IUiProvider::FPurposeInfo(
		"Navigation", "Content", NAME_None,
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("NavigationContent_PurposeDescription", "Display the currently active view(s) for a navigation context.")
	);
}

IUiProvider::FPurposeInfo FPurposes::NavigationViewPurposeInfo()
{
	return IUiProvider::FPurposeInfo(
		"Navigation", "View", NAME_None,
		IUiProvider::EPurposeType::UniqueByName,
		LOCTEXT("NavigationView_PurposeDescription", "The widget for a particular view/location/target.")
	);
}

}

#undef LOCTEXT_NAMESPACE