// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FArtifactInstallRequest;
class SWindow;
struct FArtifactInstallFlowOptions;

namespace UE::ArtifactInstaller::UI::Private
{
class FArtifactConsentWindow
{
public:
	/** Show while the request is awaiting download size confirmation or license agreement acceptance. */
	static TSharedPtr<SWindow> Show(TSharedRef<FArtifactInstallRequest> InRequest, const FArtifactInstallFlowOptions& InOptions);

	/** Closes the window without canceling the underlying request. */
	static void Close(TSharedPtr<SWindow>& InOutWindow);
};
}
