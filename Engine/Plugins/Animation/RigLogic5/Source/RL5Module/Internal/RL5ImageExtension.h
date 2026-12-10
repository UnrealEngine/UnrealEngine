// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DNA3ImageExtension.h"
#include "RL5Configuration.h"
#if WITH_EDITOR
#include "Cooker/CookDependency.h"
#endif

#include <riglogic5/riglogic/CompiledUnits.h>

namespace UE::RL5Module::Private
{
	// The one reader of a.RigLogic5.RepresentationPolicy: what a residency made from here on asks a window in, and
	// whether a cook dumps compiled units at all. Game thread.
	RL5MODULE_API rl5::UnitRepresentation RepresentationPolicy();
}

// RigLogic 5's image extension: a member of FRL5Module, registered with FDNA3Module in its StartupModule and
// unregistered in its ShutdownModule. Game thread.
class FRL5ImageExtension final : public IDNA3ImageExtension
{
public:
	RL5MODULE_API virtual const n2io::ImageFilter* GetInlineUnits() const override;
	// URL5Settings' LOD limit and residency pair for PlatformName.
	RL5MODULE_API virtual FDNA3AssetSettings GetProjectSettings(FName PlatformName) const override;
#if WITH_EDITOR
	// The dump of the compiled units under Target's Configuration; NothingToAdd under Source.
	RL5MODULE_API virtual FDNA3CookedImage CookImage(const FDNA3Image& SourceImage, n2io::PersistentId Composition, const ITargetPlatform* Target) const override;
	// rl5::CompiledUnits::validate (StorageType) of Cooked under GetDumpConfiguration(Composition, Target) at the storage
	// type this machine resolves it to, the one its dump states; a refused rig is a refusal. Game thread.
	RL5MODULE_API virtual FString ValidateCookedImage(const FDNA3Image& Cooked, n2io::PersistentId Composition, const ITargetPlatform* Target) const override;
	// The RigLogic 5 revision, the form of the configuration a cooked package carries, the representation policy and the
	// Configuration a cook for Target dumps by. Game thread.
	RL5MODULE_API virtual FString GetCookKey(const ITargetPlatform* Target) const override;
	// FRL5Configuration::OfPlatform for Target, under either representation policy: what a cooked game's rig runs.
	RL5MODULE_API virtual TArray<uint8> GetCookedConfiguration(const ITargetPlatform* Target) const override;
	// What CookImage dumps by for Target, the editor's running platform where Target is null: OfPlatform with the
	// instruction set whose joints block layout URL5Settings names for Target, and the floating point model, which no
	// compiled unit's bytes depend on, at its default: neither the model nor the instruction set a game runs is in GetCookKey.
	RL5MODULE_API FRL5Configuration GetDumpConfiguration(n2io::PersistentId Composition, const ITargetPlatform* Target) const;
	// What a cook for Target depends on: the RigLogic 5 revision the compiled units are dumped by, a function of code;
	// a.RigLogic5.RepresentationPolicy for Target and URL5Settings, which hold the policy and the per-platform values a
	// cooked package carries or dumps by: values a project or a platform sets. A change of a carried value alone saves the
	// package again under the same GetCookKey, its compiled units taken from the derived data cache.
	RL5MODULE_API TArray<UE::Cook::FCookDependency, TInlineAllocator<3>> GetCookDependencies(const ITargetPlatform* Target) const;
	// Declares GetCookDependencies as the save's build dependencies: they change the cooked bytes the save writes, not
	// what a load of the package reads.
	RL5MODULE_API virtual void OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext) const override;
#endif

private:
	const rl5::InlineUnitsFilter InlineUnits;
};
