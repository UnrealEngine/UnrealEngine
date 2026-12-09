// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Commandlets/Commandlet.h"

#include "RelativeBodyConvertAnnotationsCommandlet.generated.h"

/**
 * Moves Relative IK annotations baked as animation attributes into annotation assets, exactly as cooking would have baked them, and saves the result.
 *
 *   -run=RelativeBodyConvertAnnotations -Sequences=/Game/Path/SequenceA,/Game/Path/SequenceB
 *   -run=RelativeBodyConvertAnnotations -Paths=/Game/Animation/Emotes,/Game/Animation/Other
 *
 * Sequences without the attributes are skipped. -KeepOldAttributes leaves the converted attributes on the sequences. Packages are checked out when
 * source control is enabled; otherwise they must be writable.
 */
UCLASS()
class URelativeBodyConvertAnnotationsCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	virtual int32 Main(const FString& Params) override;
};
