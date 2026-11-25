// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"


DECLARE_LOG_CATEGORY_EXTERN(LogUMG, Log, All);

#if WITH_EDITOR
class IConsoleVariable;

namespace UE::UMG::Private
{
	/** UMG.Editor.LiveEditInPIE, found once every startup module is loaded, since the UMGLiveEdit editor plugin registers it. */
	extern IConsoleVariable* LiveEditInPIEVariable;
}
#endif
