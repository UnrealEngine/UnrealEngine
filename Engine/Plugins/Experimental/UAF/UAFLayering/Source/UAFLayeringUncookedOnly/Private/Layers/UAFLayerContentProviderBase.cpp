// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Layers/UAFLayerContentProviderBase.h"

#include "UAF/AnimNodeCore/UAFAnimNodeDescUpgrade.h"

#if WITH_EDITORONLY_DATA
bool FUAFLayerContentProviderBase::ImportTextAndUpgradeModifiers(TNotNull<const UScriptStruct*> InStruct, TArray<TInstancedStruct<UE::UAF::FUAFModifierAnimNodeDesc>>& InOutModifiers,
	const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
	// The default import with native overrides off, because the caller is the native override.
	const TCHAR* Result = InStruct->ImportText(Buffer, this, Parent, PortFlags, ErrorText, InStruct->GetName(), /*bAllowNativeOverride*/ false);
	if (Result == nullptr)
	{
		return false;
	}

	Buffer = Result;
	UE::UAF::UpgradeModifierList(InOutModifiers);
	return true;
}
#endif
