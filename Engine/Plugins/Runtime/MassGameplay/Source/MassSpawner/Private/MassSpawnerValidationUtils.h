// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/NotNull.h"

class FText;
class UMassEntityTraitBase;

/** Template validation reporting shared by FMassEntityTemplateBuildContext and FMassEntityConfig::ValidateEntityTemplate. */
namespace UE::Mass::Spawner::Private
{
	/**
	 * Broadcasts UE::Mass::Debug::TraitOverridden for Trait with WITH_UNREAL_DEVELOPER_TOOLS, WITH_EDITOR, WITH_EDITORONLY_DATA and
	 * WITH_MASSENTITY_DEBUG all set and GEditor live; a no-op otherwise.
	 */
	void ReportOverriddenTrait(TNotNull<const UMassEntityTraitBase*> Trait);

#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR
	/** Shows the editor notification template validation results use; Error severity when bHasErrors, Warning otherwise. */
	void ShowValidationNotification(const FText& Message, bool bHasErrors);
#endif // WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR
}
