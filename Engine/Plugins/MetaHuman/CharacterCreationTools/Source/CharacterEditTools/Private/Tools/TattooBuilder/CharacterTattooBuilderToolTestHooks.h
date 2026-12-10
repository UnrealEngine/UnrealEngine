// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

class UCharacterEditTattooBuilderTool;
class UCharacterTattooBuilderSurfaceData;
class USkeletalMesh;
struct FCharacterTattooBuilderCompositeRequest;
class ICharacterTattooBuilderCompositor;

/**
 * Observation points of UCharacterEditTattooBuilderTool for the module's automation tests (Tool.StampCache, Tool.LiveGeometry).
 * Private to CharacterEditTools; compiled only with WITH_DEV_AUTOMATION_TESTS (never in Shipping). Game thread only.
 */
namespace UE::CharacterEditTools::Tattoo::ToolTestHooks
{
	struct FObserver
	{
		/** Every request the tool submits to its compositor (after dirty-surface skipping). */
		TFunction<void(TNotNull<const UCharacterEditTattooBuilderTool*>, const FCharacterTattooBuilderCompositeRequest&)> OnSubmit;
		/** GenerateOutputs submitted InRequest to the tool's compositor and it finished (the compositor's state can be inspected). */
		TFunction<void(TNotNull<const UCharacterEditTattooBuilderTool*>, const FCharacterTattooBuilderCompositeRequest&, ICharacterTattooBuilderCompositor&)> OnGenerateOutputs;
		/** A projection job was launched (or run inline) for InLayerId. */
		TFunction<void(TNotNull<const UCharacterEditTattooBuilderTool*>, const FGuid& /*LayerId*/)> OnProjectionLaunched;
		/** Replaces CaptureLiveGeometry (synthetic live positions without a skeletal mesh's render data). */
		TFunction<bool(TNotNull<const USkeletalMesh*>, TNotNull<const UCharacterTattooBuilderSurfaceData*>, TArray<FVector3f>&, TArray<FVector3f>&, FText&)> CaptureLiveGeometry;
	};

	/** The installed observer, or null. */
	FObserver*& GetObserver();

	/** Installs InObserver for the scope (tests). */
	class FScopedObserver
	{
	public:
		explicit FScopedObserver(FObserver& InObserver)
			: Previous(GetObserver())
		{
			GetObserver() = &InObserver;
		}

		~FScopedObserver()
		{
			GetObserver() = Previous;
		}

	private:
		FObserver* Previous;
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
