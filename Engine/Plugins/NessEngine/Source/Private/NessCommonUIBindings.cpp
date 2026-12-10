// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessBindUE.h"
#include "CommonTextBlock.h"

#if WITH_EDITORONLY_DATA

// Saves some style properties of its super classes as defaults when a text style is set
struct FCommonTextBlockSerializer
{
	using FScopedReset = ::UE::CommonUI::Private::FScopedResetStyleDerivedProperties;

UE_NESS_BEGIN_MEMBERS_WITH(UCommonTextBlock, FScopedReset, ::Ness::FNoState)
UE_NESS_END_MEMBERS()

	UE_NESS_PREPARE_SAVE(const UCommonTextBlock& Src, const Ness::FSaveContext&)
	{
		// Todo: Don't const_cast and mutate Src.
		// Can subset bindings in a local save context be an alternative to filter which super members to save?
		return FScopedReset(const_cast<UCommonTextBlock&>(Src));
	}
};
UE_NESS_BIND_EXTRA(FCommonTextBlockSerializer); // All persistent members are reflected, just reset style properties while saving

#endif // WITH_EDITORONLY_DATA
